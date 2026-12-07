// Chunk mesher: turns a MeshInput snapshot (chunk + 1-block border) into render meshes.
//
// Pipeline (all per call, thread-safe; scratch memory is thread_local so there are no per-block allocations):
//   1. Copy the block ids into a y-padded scratch volume (one extra layer below = bedrock, one above = air)
//      so every neighbour lookup in the hot loops is branch-free, and build an "opaque" byte volume.
//   2. Light: sky light (15 straight down through non-attenuating blocks, then BFS flood fill) and block light
//      (BFS from emissive blocks). Only layers up to the highest non-air block are processed.
//   3. Emit faces: opaque / cutout cubes (smooth AO + smooth light per vertex), cross plants, and water
//      (sloped surfaces, flow vectors, waterfalls).
//
// Conventions (see Block.h / MathTypes.h): left-handed, +Y up, Face order +X,-X,+Y,-Y,+Z,-Z. Quads are emitted
// with corners 0..3 = bottom-left, top-left, top-right, bottom-right as seen from OUTSIDE, which is clockwise =
// front face for D3D11's default rasteriser state. In texture space v = 0 is the top edge of a side face.
//
// Known limitation: light is computed inside the padded snapshot only, so light that would enter the chunk
// from further than one block outside its border is not seen (border cells themselves do emit inwards).
#include <cmath>
#include <cstdint>
#include <cstring>

#include "world/Mesh.h"

namespace
{
constexpr int SX = MeshInput::SX;
constexpr int SZ = MeshInput::SZ;
constexpr int SY = MeshInput::SY;
constexpr int LAYER = SX * SZ;               // cells per horizontal layer (contiguous in memory)
constexpr int SCRATCH_VOL = (SY + 2) * LAYER; // y-padded: scratch layer s holds world y = s - 1
constexpr int TOP_LAYER_START = (SY + 1) * LAYER;

constexpr float WATER_FALL_SPEED = 1.75f;     // v-scroll speed of falling water sides
constexpr float WATER_FLOW_MIN = 0.6f;        // flow speed range of sloped water tops
constexpr float WATER_FLOW_MAX = 1.5f;

enum Kind : uint8_t
{
    K_NONE,
    K_OPAQUE,
    K_CUTOUT,
    K_CROSS,
    K_FLAT,
    K_WATER
};

// Unit-cube corner of each face: corners 0..3 = bottom-left, top-left, top-right, bottom-right seen from outside.
const int8_t kFaceCorner[6][4][3] = {
    {{1, 0, 0}, {1, 1, 0}, {1, 1, 1}, {1, 0, 1}}, // +X (right = +Z)
    {{0, 0, 1}, {0, 1, 1}, {0, 1, 0}, {0, 0, 0}}, // -X (right = -Z)
    {{0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 1, 0}}, // +Y (up = +Z, right = +X)
    {{1, 0, 0}, {1, 0, 1}, {0, 0, 1}, {0, 0, 0}}, // -Y
    {{1, 0, 1}, {1, 1, 1}, {0, 1, 1}, {0, 0, 1}}, // +Z (right = -X)
    {{0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0}}, // -Z (right = +X)
};
const int8_t kFaceDir[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
const float kCornerUV[4][2] = {{0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}};

// Static lookup tables, built once.
struct Tables
{
    uint8_t kind[256] = {};
    uint8_t opaque[256] = {};
    uint8_t atten[256] = {};    // sky light attenuation by 1 when passing through (water, leaves)
    uint8_t emission[256] = {};
    uint8_t leaves[256] = {};   // cutout + waving
    uint8_t waving[256] = {};
    uint8_t foliage[256] = {};  // BlockInfo::foliageFaces
    uint8_t fullHeight[256] = {}; // BlockInfo::fullHeight (cross plants spanning the block)
    uint8_t tex[256][6] = {};
    int faceOff[6] = {};        // flat scratch-index offset of the neighbour in each face direction
    int vtxOff[6][4][4] = {};   // per face/corner: offsets of {face-side cell, side1, side2, corner} cells
    uint8_t dirMask[LAYER] = {}; // horizontal moves that stay inside the padded area: bit0 +x, 1 -x, 2 +z, 3 -z

    Tables()
    {
        for (int id = 0; id < static_cast<int>(BlockId::Count); ++id)
        {
            const BlockInfo& b = GetBlockInfo(static_cast<BlockId>(id));
            kind[id] = b.render == RenderType::Opaque   ? K_OPAQUE
                       : b.render == RenderType::Cutout ? K_CUTOUT
                       : b.render == RenderType::Cross  ? K_CROSS
                       : b.render == RenderType::Flat   ? K_FLAT
                       : b.render == RenderType::Water  ? K_WATER
                                                        : K_NONE;
            opaque[id] = b.opaque ? 1 : 0;
            emission[id] = b.emission;
            waving[id] = b.waving ? 1 : 0;
            foliage[id] = b.foliageFaces;
            fullHeight[id] = b.fullHeight ? 1 : 0;
            leaves[id] = (b.render == RenderType::Cutout && b.waving) ? 1 : 0;
            atten[id] = (leaves[id] || b.render == RenderType::Water) ? 1 : 0;
            for (int f = 0; f < 6; ++f) tex[id][f] = static_cast<uint8_t>(b.tex[f]);
        }

        for (int f = 0; f < 6; ++f)
        {
            const int8_t* d = kFaceDir[f];
            faceOff[f] = d[0] + d[2] * SX + d[1] * LAYER;
            int axis = d[0] != 0 ? 0 : (d[1] != 0 ? 1 : 2);
            int t1 = (axis + 1) % 3, t2 = (axis + 2) % 3;
            for (int k = 0; k < 4; ++k)
            {
                const int8_t* c = kFaceCorner[f][k];
                int s1 = c[t1] * 2 - 1, s2 = c[t2] * 2 - 1;
                auto off = [&](int a1, int a2)
                {
                    int v[3] = {d[0], d[1], d[2]};
                    v[t1] += a1;
                    v[t2] += a2;
                    return v[0] + v[2] * SX + v[1] * LAYER;
                };
                vtxOff[f][k][0] = off(0, 0);
                vtxOff[f][k][1] = off(s1, 0);
                vtxOff[f][k][2] = off(0, s2);
                vtxOff[f][k][3] = off(s1, s2);
            }
        }

        for (int c = 0; c < LAYER; ++c)
        {
            int x = c % SX, z = c / SX;
            dirMask[c] = static_cast<uint8_t>((x < SX - 1 ? 1 : 0) | (x > 0 ? 2 : 0) | (z < SZ - 1 ? 4 : 0) |
                                              (z > 0 ? 8 : 0));
        }
    }
};

const Tables& GetTables()
{
    static const Tables t;
    return t;
}

// Per-thread scratch volumes (y-padded). Reused between calls, so steady state does not allocate.
struct Scratch
{
    std::vector<uint8_t> ids, opq, sky, blk;
    std::vector<int> queue;
    Scratch()
    {
        ids.resize(SCRATCH_VOL);
        opq.resize(SCRATCH_VOL);
        sky.resize(SCRATCH_VOL);
        blk.resize(SCRATCH_VOL);
        queue.reserve(1 << 15);
    }
};

// ---------------------------------------------------------------------------------------------------------
// Lighting
// ---------------------------------------------------------------------------------------------------------

// Flood fill: every queued cell spreads (light - 1) into non-opaque neighbours that are darker.
void Propagate(uint8_t* light, const uint8_t* opq, std::vector<int>& q, const Tables& tb)
{
    for (size_t head = 0; head < q.size(); ++head)
    {
        int i = q[head];
        int l = light[i];
        if (l <= 1) continue;
        uint8_t nl = static_cast<uint8_t>(l - 1);
        uint8_t mask = tb.dirMask[i % LAYER];
        auto spread = [&](int n)
        {
            if (!opq[n] && light[n] < nl)
            {
                light[n] = nl;
                q.push_back(n);
            }
        };
        if (mask & 1) spread(i + 1);
        if (mask & 2) spread(i - 1);
        if (mask & 4) spread(i + SX);
        if (mask & 8) spread(i - SX);
        if (i < TOP_LAYER_START) spread(i + LAYER);
        if (i >= LAYER) spread(i - LAYER);
    }
    q.clear();
}

// Fills scratch ids/opq/sky/blk from the input. Returns the highest non-air layer (world y), or -1 if empty.
int PrepareScratch(const MeshInput& in, Scratch& s, const Tables& tb)
{
    uint8_t* ids = s.ids.data();
    uint8_t* opq = s.opq.data();

    // Highest layer containing any non-air block (a layer, border included, is contiguous in memory).
    static const uint8_t zeros[LAYER] = {};
    const uint8_t* src = reinterpret_cast<const uint8_t*>(in.blocks.data());
    int top = -1;
    for (int y = SY - 1; y >= 0; --y)
    {
        if (std::memcmp(src + y * LAYER, zeros, LAYER) != 0)
        {
            top = y;
            break;
        }
    }
    if (top < 0) return -1;

    // ids: layer 0 = bedrock, layers 1..SY = input, layer SY+1 = air.
    std::memset(ids, static_cast<int>(BlockId::Bedrock), LAYER);
    std::memcpy(ids + LAYER, src, static_cast<size_t>(SY) * LAYER);
    std::memset(ids + TOP_LAYER_START, 0, LAYER);

    // opaque volume (world layers above `top` are all air, so only the used part is converted)
    std::memset(opq, 1, LAYER);
    int usedEnd = (top + 2) * LAYER; // scratch layers 0..top+1
    for (int i = LAYER; i < usedEnd; ++i) opq[i] = tb.opaque[ids[i]];
    std::memset(opq + usedEnd, 0, static_cast<size_t>(SCRATCH_VOL - usedEnd));

    // ---- sky light: direct column pass ----
    uint8_t* sky = s.sky.data();
    uint8_t* blk = s.blk.data();
    std::memset(blk, 0, SCRATCH_VOL);
    std::memset(sky, 0, LAYER);
    std::memset(sky + usedEnd, 15, static_cast<size_t>(SCRATCH_VOL - usedEnd));
    uint8_t cur[LAYER];
    std::memset(cur, 15, sizeof(cur));
    for (int y = top; y >= 0; --y)
    {
        int base = (y + 1) * LAYER;
        for (int c = 0; c < LAYER; ++c)
        {
            int i = base + c;
            uint8_t v = cur[c];
            if (opq[i]) v = 0;
            else if (tb.atten[ids[i]] && v > 0) --v;
            cur[c] = v;
            sky[i] = v;
        }
    }

    // ---- seeds for the flood fills ----
    std::vector<int>& q = s.queue;
    q.clear();
    std::vector<int> blockSeeds; // emitters are rare; a tiny local vector avoids a second scratch member
    for (int i = LAYER; i < usedEnd; ++i)
    {
        if (tb.emission[ids[i]])
        {
            blk[i] = tb.emission[ids[i]];
            blockSeeds.push_back(i);
        }
        if (opq[i]) continue;
        int l = sky[i];
        if (l < 2) continue;
        uint8_t mask = tb.dirMask[i % LAYER];
        int lo = l - 1;
        bool seed = ((mask & 1) && !opq[i + 1] && sky[i + 1] < lo) || ((mask & 2) && !opq[i - 1] && sky[i - 1] < lo) ||
                    ((mask & 4) && !opq[i + SX] && sky[i + SX] < lo) ||
                    ((mask & 8) && !opq[i - SX] && sky[i - SX] < lo) || (!opq[i - LAYER] && sky[i - LAYER] < lo);
        if (seed) q.push_back(i);
    }
    Propagate(sky, opq, q, tb);
    if (!blockSeeds.empty())
    {
        q.assign(blockSeeds.begin(), blockSeeds.end());
        Propagate(blk, opq, q, tb);
    }
    return top;
}

// ---------------------------------------------------------------------------------------------------------
// Emission helpers
// ---------------------------------------------------------------------------------------------------------

struct Ctx
{
    const MeshInput& in;
    const Tables& tb;
    const uint8_t* ids;
    const uint8_t* opq;
    const uint8_t* sky;
    const uint8_t* blk;
    float ox, oz; // world position of the chunk's local (0,0)
};

struct VLight
{
    uint32_t ao, sky, blk;
};

// Smooth AO (opaque blocks only) and smooth light of one face vertex. `i` = scratch index of the block.
inline VLight SampleVertex(const Ctx& c, int face, int k, int i)
{
    const int* o = c.tb.vtxOff[face][k];
    int ib = i + o[0], i1 = i + o[1], i2 = i + o[2], ic = i + o[3];
    int s1 = c.opq[i1], s2 = c.opq[i2], cc = c.opq[ic];
    VLight r;
    r.ao = (s1 && s2) ? 0u : static_cast<uint32_t>(3 - (s1 + s2 + cc));

    int sumS = 0, sumB = 0, n = 0;
    if (!c.opq[ib])
    {
        sumS += c.sky[ib];
        sumB += c.blk[ib];
        ++n;
    }
    if (!s1)
    {
        sumS += c.sky[i1];
        sumB += c.blk[i1];
        ++n;
    }
    if (!s2)
    {
        sumS += c.sky[i2];
        sumB += c.blk[i2];
        ++n;
    }
    if (!(s1 && s2) && !cc)
    {
        sumS += c.sky[ic];
        sumB += c.blk[ic];
        ++n;
    }
    if (n == 0)
    {
        r.sky = r.blk = 0;
    }
    else
    {
        r.sky = static_cast<uint32_t>((sumS + n / 2) / n);
        r.blk = static_cast<uint32_t>((sumB + n / 2) / n);
    }
    return r;
}

// Appends a quad (corners in clockwise order from outside). `flip` selects the 1-3 diagonal.
inline void PushQuad(MeshBuffers& buf, const ChunkVertex (&v)[4], bool flip)
{
    uint32_t base = static_cast<uint32_t>(buf.vertices.size());
    buf.vertices.insert(buf.vertices.end(), v, v + 4);
    if (!flip)
    {
        const uint32_t idx[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
        buf.indices.insert(buf.indices.end(), idx, idx + 6);
    }
    else
    {
        const uint32_t idx[6] = {base + 1, base + 2, base + 3, base + 1, base + 3, base};
        buf.indices.insert(buf.indices.end(), idx, idx + 6);
    }
}

void EmitCubeFace(const Ctx& c, MeshBuffers& buf, int face, int i, int lx, int ly, int lz, uint32_t tex,
                  uint32_t flags, uint32_t extraBits = 0)
{
    ChunkVertex v[4];
    VLight l[4];
    for (int k = 0; k < 4; ++k)
    {
        l[k] = SampleVertex(c, face, k, i);
        const int8_t* cr = kFaceCorner[face][k];
        v[k].pos[0] = c.ox + static_cast<float>(lx + cr[0]);
        v[k].pos[1] = static_cast<float>(ly + cr[1]);
        v[k].pos[2] = c.oz + static_cast<float>(lz + cr[2]);
        v[k].uv[0] = kCornerUV[k][0];
        v[k].uv[1] = kCornerUV[k][1];
        v[k].flow[0] = v[k].flow[1] = 0.0f;
        v[k].packed = PackVertex(static_cast<uint32_t>(face), l[k].ao, tex, flags, l[k].sky, l[k].blk) | extraBits;
    }
    // Split along the diagonal joining the brighter pair of corners (avoids AO anisotropy artifacts).
    PushQuad(buf, v, (l[0].ao + l[2].ao) < (l[1].ao + l[3].ao));
}

inline uint32_t HashPos(int x, int y, int z)
{
    uint32_t h = static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u ^
                 static_cast<uint32_t>(z) * 83492791u;
    h ^= h >> 16;
    h *= 0x7feb352dU;
    h ^= h >> 15;
    h *= 0x846ca68bU;
    h ^= h >> 16;
    return h;
}

// Cross plant: two vertical quads along the block's diagonals, emitted once each (the cutout pass renders with
// culling off, so both sides are visible). Normal index is +Y so plants are shaded like the ground they stand on.
// Position/size are hashed from the world position; WAVING_PLANT is set on the two top vertices only.
void EmitCross(const Ctx& c, MeshBuffers& buf, BlockId id, int i, int lx, int ly, int lz)
{
    // Full-height plants (vines, reeds) stack: same jitter for every block of a column, no random height.
    const bool full = c.tb.fullHeight[static_cast<int>(id)] != 0;
    uint32_t h = HashPos(static_cast<int>(c.ox) + lx, full ? 0 : ly, static_cast<int>(c.oz) + lz);
    float r0 = static_cast<float>(h & 255u) / 255.0f;
    float r1 = static_cast<float>((h >> 8) & 255u) / 255.0f;
    float r2 = static_cast<float>((h >> 16) & 255u) / 255.0f;
    float r3 = static_cast<float>((h >> 24) & 255u) / 255.0f;
    float cx = c.ox + static_cast<float>(lx) + 0.5f + (r0 - 0.5f) * (full ? 0.2f : 0.3f);
    float cz = c.oz + static_cast<float>(lz) + 0.5f + (r1 - 0.5f) * (full ? 0.2f : 0.3f);
    float half = (full ? 0.5f : 0.45f) * (0.85f + 0.3f * r2); // half extent along each of x and z
    float height = full ? 1.0f : 0.8f + 0.2f * r3;
    float y0 = static_cast<float>(ly);

    uint32_t tex = c.tb.tex[static_cast<int>(id)][FACE_POS_Y];
    // The top vertices sway; a plant with another full-height plant above it would tear away from it.
    bool waving = c.tb.waving[static_cast<int>(id)] != 0 && !(full && c.tb.fullHeight[c.ids[i + LAYER]]);
    uint32_t sky = c.sky[i], blk = c.blk[i];
    uint32_t topFlags = waving ? VFLAG_WAVING_PLANT : 0;
    uint32_t extraBits = VBIT_PLANT | (c.tb.foliage[static_cast<int>(id)] ? VBIT_FOLIAGE : 0u);

    for (int q = 0; q < 2; ++q)
    {
        float sz = q == 0 ? -1.0f : 1.0f; // quad 0: (-,-)->(+,+), quad 1: (-,+)->(+,-)
        ChunkVertex v[4];
        const float px[4] = {-half, -half, half, half};
        const float pz[4] = {-half * sz, -half * sz, half * sz, half * sz};
        const float py[4] = {0.0f, height, height, 0.0f};
        for (int k = 0; k < 4; ++k)
        {
            v[k].pos[0] = cx + px[k];
            v[k].pos[1] = y0 + py[k];
            v[k].pos[2] = cz + pz[k];
            v[k].uv[0] = kCornerUV[k][0];
            v[k].uv[1] = kCornerUV[k][1];
            v[k].flow[0] = v[k].flow[1] = 0.0f;
            bool top = (k == 1 || k == 2);
            v[k].packed = PackVertex(FACE_POS_Y, 3, tex, top ? topFlags : 0u, sky, blk) | extraBits;
        }
        PushQuad(buf, v, false);
    }
}

// Flat plant (lily pad, petals): one horizontal quad on the block floor, turned by a hashed angle. Lily pads rest
// just above a source water surface (0.889), petals just above the ground. Normal index is +Y; no plant bit (it is
// not a cross plant), but foliage variation applies.
void EmitFlat(const Ctx& c, MeshBuffers& buf, BlockId id, int i, int lx, int ly, int lz)
{
    uint32_t h = HashPos(static_cast<int>(c.ox) + lx, ly, static_cast<int>(c.oz) + lz);
    float r0 = static_cast<float>(h & 255u) / 255.0f;
    float r1 = static_cast<float>((h >> 8) & 255u) / 255.0f;
    float r2 = static_cast<float>((h >> 16) & 255u) / 255.0f;
    const bool lily = id == BlockId::LilyPad;
    float cx = c.ox + static_cast<float>(lx) + 0.5f + (r0 - 0.5f) * 0.25f;
    float cz = c.oz + static_cast<float>(lz) + 0.5f + (r1 - 0.5f) * 0.25f;
    float y = static_cast<float>(ly) + (lily ? -0.095f : 0.02f);
    float half = lily ? 0.46f : 0.5f;
    float ang = r2 * 6.2831853f;
    float ca = std::cos(ang) * half, sa = std::sin(ang) * half;
    // Corners 0..3 bottom-left, top-left, top-right, bottom-right of the texture.
    const float ux[4] = {-1, -1, 1, 1}, uz[4] = {-1, 1, 1, -1};
    uint32_t tex = c.tb.tex[static_cast<int>(id)][FACE_POS_Y];
    uint32_t sky = c.sky[i], blk = c.blk[i];
    uint32_t extraBits = c.tb.foliage[static_cast<int>(id)] ? VBIT_FOLIAGE : 0u;
    ChunkVertex v[4];
    for (int k = 0; k < 4; ++k)
    {
        v[k].pos[0] = cx + ux[k] * ca - uz[k] * sa;
        v[k].pos[1] = y;
        v[k].pos[2] = cz + ux[k] * sa + uz[k] * ca;
        v[k].uv[0] = kCornerUV[k][0];
        v[k].uv[1] = kCornerUV[k][1];
        v[k].flow[0] = v[k].flow[1] = 0.0f;
        v[k].packed = PackVertex(FACE_POS_Y, 3, tex, 0u, sky, blk) | extraBits;
    }
    PushQuad(buf, v, false);
}

// ---- Water ----

inline float WaterCellHeight(const Ctx& c, int i)
{
    return WaterSurfaceHeight(c.in.meta[i - LAYER]);
}

// Surface height at a block corner (ox, oz = +-1 selects the corner): average over the water cells sharing it.
// A falling block, or any sharing cell with water above it, makes the corner full height (seamless columns).
float WaterCornerHeight(const Ctx& c, int i, int ox, int oz)
{
    const uint8_t water = static_cast<uint8_t>(BlockId::Water);
    if (WaterIsFalling(c.in.meta[i - LAYER])) return 1.0f;
    const int cells[4] = {i, i + ox, i + oz * SX, i + ox + oz * SX};
    float sum = 0.0f;
    int n = 0;
    for (int k = 0; k < 4; ++k)
    {
        int ci = cells[k];
        if (c.ids[ci] != water) continue;
        if (c.ids[ci + LAYER] == water) return 1.0f;
        sum += WaterCellHeight(c, ci);
        ++n;
    }
    float h = n ? sum / static_cast<float>(n) : 0.0f;
    return h < 0.05f ? 0.05f : h;
}

// Downhill flow of a water top surface (world XZ). Neighbour heights: water -> its surface (1.0 with water above);
// air with water below -> lower than anything (water pours over the edge); solids / dry air are ignored.
void WaterTopFlow(const Ctx& c, int i, float out[2])
{
    const uint8_t water = static_cast<uint8_t>(BlockId::Water);
    static const int faces[4] = {FACE_POS_X, FACE_NEG_X, FACE_POS_Z, FACE_NEG_Z};
    float self = WaterCellHeight(c, i);
    float gx = 0.0f, gz = 0.0f;
    for (int f : faces)
    {
        int n = i + c.tb.faceOff[f];
        float hn;
        if (c.ids[n] == water)
            hn = (c.ids[n + LAYER] == water) ? 1.0f : WaterCellHeight(c, n);
        else if (!c.opq[n] && c.ids[n - LAYER] == water)
            hn = WaterCellHeight(c, n - LAYER) - 1.0f;
        else
            continue;
        float d = self - hn;
        gx += d * kFaceDir[f][0];
        gz += d * kFaceDir[f][2];
    }
    float len = std::sqrt(gx * gx + gz * gz);
    if (len < 1e-4f)
    {
        out[0] = out[1] = 0.0f;
        return;
    }
    float speed = WATER_FLOW_MIN + std::fmin(len * 2.5f, WATER_FLOW_MAX - WATER_FLOW_MIN);
    out[0] = gx / len * speed;
    out[1] = gz / len * speed;
}

void EmitWater(const Ctx& c, MeshBuffers& buf, int i, int lx, int ly, int lz)
{
    const uint8_t water = static_cast<uint8_t>(BlockId::Water);
    const uint32_t tex = static_cast<uint32_t>(TextureId::Water);
    const uint8_t meta = c.in.meta[i - LAYER];
    const bool falling = WaterIsFalling(meta);

    uint8_t aboveId = c.ids[i + LAYER];
    bool top = aboveId != water && !c.opq[i + LAYER];
    bool bottom = c.ids[i - LAYER] == static_cast<uint8_t>(BlockId::Air) && ly > 0;
    static const int sideFaces[4] = {FACE_POS_X, FACE_NEG_X, FACE_POS_Z, FACE_NEG_Z};
    bool side[4];
    bool anySide = false;
    for (int s = 0; s < 4; ++s)
    {
        uint8_t n = c.ids[i + c.tb.faceOff[sideFaces[s]]];
        side[s] = n != water && !c.tb.opaque[n];
        anySide |= side[s];
    }
    if (!top && !bottom && !anySide) return; // fully enclosed: the common case inside oceans

    float wx = c.ox + static_cast<float>(lx);
    float wz = c.oz + static_cast<float>(lz);
    float fy = static_cast<float>(ly);

    // Corner heights indexed [cx][cz]
    float ch[2][2];
    if (top || anySide)
        for (int cx = 0; cx < 2; ++cx)
            for (int cz = 0; cz < 2; ++cz) ch[cx][cz] = WaterCornerHeight(c, i, cx ? 1 : -1, cz ? 1 : -1);

    ChunkVertex v[4];
    if (top)
    {
        float flow[2];
        WaterTopFlow(c, i, flow);
        for (int k = 0; k < 4; ++k)
        {
            VLight l = SampleVertex(c, FACE_POS_Y, k, i);
            const int8_t* cr = kFaceCorner[FACE_POS_Y][k];
            v[k].pos[0] = wx + cr[0];
            v[k].pos[1] = fy + ch[cr[0]][cr[2]];
            v[k].pos[2] = wz + cr[2];
            v[k].uv[0] = v[k].pos[0];
            v[k].uv[1] = v[k].pos[2];
            v[k].flow[0] = flow[0];
            v[k].flow[1] = flow[1];
            v[k].packed = PackVertex(FACE_POS_Y, 3, tex, VFLAG_WATER, l.sky, l.blk);
        }
        // diagonal between the corners with the more similar heights keeps the surface smooth
        bool flip = std::fabs(v[0].pos[1] - v[2].pos[1]) > std::fabs(v[1].pos[1] - v[3].pos[1]);
        PushQuad(buf, v, flip);
    }

    if (bottom)
    {
        for (int k = 0; k < 4; ++k)
        {
            VLight l = SampleVertex(c, FACE_NEG_Y, k, i);
            const int8_t* cr = kFaceCorner[FACE_NEG_Y][k];
            v[k].pos[0] = wx + cr[0];
            v[k].pos[1] = fy;
            v[k].pos[2] = wz + cr[2];
            v[k].uv[0] = v[k].pos[0];
            v[k].uv[1] = v[k].pos[2];
            v[k].flow[0] = v[k].flow[1] = 0.0f;
            v[k].packed = PackVertex(FACE_NEG_Y, 3, tex, VFLAG_WATER, l.sky, l.blk);
        }
        PushQuad(buf, v, false);
    }

    for (int s = 0; s < 4; ++s)
    {
        if (!side[s]) continue;
        int f = sideFaces[s];
        uint32_t flags = VFLAG_WATER | (falling ? VFLAG_FALLING : 0u);
        for (int k = 0; k < 4; ++k)
        {
            VLight l = SampleVertex(c, f, k, i);
            const int8_t* cr = kFaceCorner[f][k];
            float h = cr[1] ? ch[cr[0]][cr[2]] : 0.0f;
            float px = wx + cr[0], pz = wz + cr[2];
            v[k].pos[0] = px;
            v[k].pos[1] = fy + h;
            v[k].pos[2] = pz;
            // u runs to the right as seen from outside; v grows downward, continuous across blocks.
            v[k].uv[0] = f == FACE_POS_X ? pz : f == FACE_NEG_X ? -pz : f == FACE_POS_Z ? -px : px;
            v[k].uv[1] = -(fy + h);
            v[k].flow[0] = 0.0f;
            v[k].flow[1] = falling ? WATER_FALL_SPEED : 0.0f;
            v[k].packed = PackVertex(static_cast<uint32_t>(f), 3, tex, flags, l.sky, l.blk);
        }
        PushQuad(buf, v, false);
    }
}

void ReserveBuffers(MeshBuffers& b, size_t verts)
{
    b.Clear();
    if (b.vertices.capacity() < verts) b.vertices.reserve(verts);
    if (b.indices.capacity() < verts + verts / 2) b.indices.reserve(verts + verts / 2);
}
} // namespace

void BuildChunkMesh(const MeshInput& input, ChunkMesh& out)
{
    out.coord = input.coord;
    ReserveBuffers(out.opaque, 4096);
    ReserveBuffers(out.cutout, 512);
    ReserveBuffers(out.water, 256);

    const Tables& tb = GetTables();
    thread_local Scratch scratch;
    int top = PrepareScratch(input, scratch, tb);
    if (top < 0) return;

    Ctx c{input,
          tb,
          scratch.ids.data(),
          scratch.opq.data(),
          scratch.sky.data(),
          scratch.blk.data(),
          static_cast<float>(input.coord.x * CHUNK_SIZE_X),
          static_cast<float>(input.coord.z * CHUNK_SIZE_Z)};
    const uint8_t* ids = c.ids;
    const uint8_t* opq = c.opq;

    for (int y = 0; y <= top; ++y)
    {
        for (int z = 0; z < CHUNK_SIZE_Z; ++z)
        {
            int rowBase = ((y + 1) * SZ + (z + 1)) * SX + 1;
            for (int x = 0; x < CHUNK_SIZE_X; ++x)
            {
                int i = rowBase + x;
                uint8_t id = ids[i];
                if (id == 0) continue;

                switch (tb.kind[id])
                {
                case K_OPAQUE:
                    for (int f = 0; f < 6; ++f)
                    {
                        if (opq[i + tb.faceOff[f]]) continue;
                        EmitCubeFace(c, out.opaque, f, i, x, y, z, tb.tex[id][f], 0,
                                     ((tb.foliage[id] >> f) & 1u) ? VBIT_FOLIAGE : 0u);
                    }
                    break;

                case K_CUTOUT:
                {
                    bool leaves = tb.leaves[id] != 0;
                    uint32_t flags = tb.waving[id] ? VFLAG_WAVING_LEAVES : 0u;
                    // Leaves keep faces towards other leaves (denser look) unless fully enclosed; glass culls
                    // against identical glass.
                    bool enclosed = false;
                    if (leaves)
                    {
                        enclosed = true;
                        for (int f = 0; f < 6 && enclosed; ++f)
                        {
                            uint8_t n = ids[i + tb.faceOff[f]];
                            enclosed = tb.opaque[n] || tb.leaves[n];
                        }
                        if (enclosed) break;
                    }
                    for (int f = 0; f < 6; ++f)
                    {
                        int n = i + tb.faceOff[f];
                        if (opq[n]) continue;
                        if (!leaves && ids[n] == id) continue;
                        EmitCubeFace(c, out.cutout, f, i, x, y, z, tb.tex[id][f], flags,
                                     ((tb.foliage[id] >> f) & 1u) ? VBIT_FOLIAGE : 0u);
                    }
                    break;
                }

                case K_CROSS:
                    EmitCross(c, out.cutout, static_cast<BlockId>(id), i, x, y, z);
                    break;

                case K_FLAT:
                    EmitFlat(c, out.cutout, static_cast<BlockId>(id), i, x, y, z);
                    break;

                case K_WATER:
                    EmitWater(c, out.water, i, x, y, z);
                    break;

                default:
                    break;
                }
            }
        }
    }
}
