#pragma once
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/MathTypes.h"
#include "game/Entity.h"
#include "game/Rig.h"
#include "world/Block.h"
#include "world/Dimension.h"
#include "world/gen/layers/DungeonLayout.h"

// ---------------------------------------------------------------------------------------------
// Data shared by the DungeonSystem files (system, traps, puzzles, boss, effects, items, the Surface hollows).
// Everything here is plain data owned by DungeonSystem; the boss and the interactive props are Entities.
// ---------------------------------------------------------------------------------------------
namespace dungeon
{
// Visual style of traps, projectiles, eruptions and hazards.
enum class Fx : uint8_t
{
    Rock,      // stone spikes, falling stalactites, thrown boulders
    Crystal,   // glowing crystal shards
    Thorn,     // green thorny roots / vines
    Fire,      // flame jets, fireballs, lava geysers
    Star,      // falling stars (dream)
    Lightning, // telegraphed bolts (sky)
    Dart,      // wall darts
    Seed,      // lobbed seed pods that sprout thorns
    Feather,   // razor feathers
    Moon,      // slow drifting moon-dust orbs
    Gust,      // wind waves (push more than they hurt)
    Prism,     // fast prismatic bolts
    Steel      // plain metal spikes / blades
};

struct LayerTheme
{
    const char* key;    // "caves", "crystal", ... (item keys, boss tags)
    uint32_t glow;      // accent glow 0xRRGGBB
    uint32_t metal;     // trap metal 0xRRGGBB
    Fx hazard;          // arena hazard style
    Fx spikes;          // default spike style
    float damage;       // trap / boss damage multiplier
    float mobLevel;     // ICombat::SpawnMob level
    int tier;           // loot tier 0..6 (Cozy material tiers)
};
const LayerTheme& ThemeFor(Dimension d);

// sRGB box colour from 0xRRGGBB.
inline uint32_t Col(uint32_t rgb, uint32_t a = 255) { return RGBA8((rgb >> 16) & 255u, (rgb >> 8) & 255u, rgb & 255u, a); }
// Linear-ish light colour (for PointLight) from 0xRRGGBB times an intensity.
inline Vec3 LightRgb(uint32_t rgb, float k)
{
    auto c = [](uint32_t v) { float f = static_cast<float>(v & 255u) / 255.0f; return f * f; };
    return Vec3(c(rgb >> 16), c(rgb >> 8), c(rgb)) * k;
}
inline uint32_t Hash32(uint32_t h)
{
    h ^= h >> 16, h *= 0x7FEB352Du, h ^= h >> 15, h *= 0x846CA68Bu, h ^= h >> 16;
    return h;
}
inline float Hash01(uint32_t h) { return static_cast<float>(Hash32(h) & 0xFFFFFFu) / 16777216.0f; }
// 0xRRGGBB colour of an effect style, and whether it glows.
uint32_t FxColor(Fx f);
bool FxGlows(Fx f);
// Linear float[4] particle colour from 0xRRGGBB (alpha a, brightness k).
void ParticleColor(uint32_t rgb, float k, float a, float out[4]);

// Appends a glowing (emissive, shadowless) box.
inline RenderBox& PushGlow(std::vector<RenderBox>& out, const Mat34& m, const Vec3& c, const Vec3& s, uint32_t rgb,
                           float emissive, float alpha = 1.0f)
{
    RenderBox& b = PushBox(out, m, c, s, Col(rgb, static_cast<uint32_t>(Saturate(alpha) * 255.0f + 0.5f)),
                           BOX_EMISSIVE | BOX_NO_SHADOW);
    b.emissive = static_cast<uint8_t>(Saturate(emissive) * 255.0f);
    return b;
}
inline void PushLight(RenderList& out, const Vec3& p, float radius, const Vec3& color, float flicker = 0.0f)
{
    if (out.lights.size() >= static_cast<size_t>(MAX_POINT_LIGHTS)) return;
    PointLight l;
    l.pos[0] = p.x, l.pos[1] = p.y, l.pos[2] = p.z;
    l.radius = radius;
    l.color[0] = color.x, l.color[1] = color.y, l.color[2] = color.z;
    l.flicker = flicker;
    out.lights.push_back(l);
}

// ---- Dungeon contents (rebuilt from the world blocks the first time a dungeon activates) ----
enum class TrapKind : uint8_t
{
    Spikes,  // spikes / shards / vines / illusions: floor tiles rising in waves (rumble + glint first)
    Darts,   // darts / gusts: wall shooters firing across the walkways (the eye glows first)
    Flames,  // flames / lava: floor vents along the walkways, two arms at a time (sputter first)
    Blade,   // gravity: a spinning moon-scythe at ankle height (jump it)
    Boulder  // flood: a boulder rolling back and forth (it rocks and rumbles before it goes)
};
enum class PuzzleKind : uint8_t
{
    Plates,    // stand on all four plates before they pop back up
    Levers,    // set four levers to the pattern on the rune plaque
    LightsOut, // braziers / winds / stars: each toggles itself and its neighbours; light them all
    Sequence,  // crystals / glyphs: touch them in the order they light up
    Mirrors    // rotate the mirrors to guide the light beam into the receiver
};

struct Room
{
    int index = -1;
    DungeonRoomKind kind = DungeonRoomKind::Hall;
    int cx = 0, cz = 0, fy = 0;                      // centre column, feet level
    int minX = 0, maxX = 0, minZ = 0, maxZ = 0, topY = 0; // interior air (measured from the world)
    bool ok = false;
};

// A doorway in a room wall (3 wide, a few high) and the door that may seal it.
struct Door
{
    enum class Role : uint8_t
    {
        Puzzle, // opens when its puzzle is solved
        Boss    // the arena doors: locked until a Dungeon Key is used (if the dungeon has a key chest), shut in a fight
    };
    Role role = Role::Puzzle;
    int room = -1, toRoom = -1, puzzle = -1;
    int side = 0;                        // 0 +X, 1 -X, 2 +Z, 3 -Z (wall of `room` the doorway is in)
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0; // wall-plane cells, inclusive
    int y0 = 0, y1 = 0;
    BlockId block = BlockId::Cobblestone;
    bool blocksIn = false;               // the blocks are in the world right now
    int anim = 0;                        // 0 idle, 1 sinking (opening), 2 rising (closing)
    float animT = 0.0f;
    Vec3 Center() const
    {
        return Vec3((x0 + x1) * 0.5f + 0.5f, (y0 + y1) * 0.5f + 0.5f, (z0 + z1) * 0.5f + 0.5f);
    }
    bool Contains(int x, int y, int z) const { return x >= x0 && x <= x1 && z >= z0 && z <= z1 && y >= y0 && y <= y1; }
};

struct TrapTile
{
    Vec3 pos;          // floor centre of the cell
    float delay = 0;   // wave offset (s)
    float h = 0;       // current rise 0..1 (render)
    int arm = 0;       // flames: which arm (0 = X arms, 1 = Z arms)
};
struct Shooter
{
    Vec3 pos, dir;     // muzzle, firing direction
    float delay = 0;   // phase offset (s)
    float lastCycle = -1;
    float warn = 0;    // 0..1 eye glow
};
struct Trap
{
    TrapKind kind = TrapKind::Spikes;
    Fx style = Fx::Steel;
    int room = -1, n = 0;
    float t = 0.0f;
    bool awake = false; // the player is close enough for it to run
    std::vector<TrapTile> tiles;
    std::vector<Shooter> shooters;
    Vec3 center;
    float bladeLen = 0.0f, bladeAngle = 0.0f;
    // boulder
    Vec3 a, b;                 // ends of the run
    float u = 0.0f, dir = 1.0f; // position along the run 0..1, direction
    float wait = 2.0f, roll = 0.0f;
    int axis = 0;              // 0 rolls along X, 1 along Z
    float soundCd = 0.0f;
};

struct PuzzleElem
{
    Vec3 pos;
    int state = 0;      // lever up/down, brazier lit, mirror orientation (0 '/', 1 '\'), plate pressed
    float glow = 0.0f;  // render pulse
    float timer = 0.0f; // plates: latch time left
    float anim = 0.0f;  // eased state (render)
    uint32_t entity = 0;
    float touchCd = 0.0f;
};
struct Puzzle
{
    PuzzleKind kind = PuzzleKind::Plates;
    Fx style = Fx::Crystal;
    std::string kindName;
    int room = -1, n = 0;
    bool solved = false;
    float solveT = 0.0f;  // seconds since solved (fanfare)
    std::vector<PuzzleElem> elems;
    int target = 0;       // levers: wanted pattern bits
    int order[4] = {0, 1, 2, 3};
    int progress = 0;     // sequence: correct touches so far
    float showT = -1.0f;  // sequence: >= 0 while the order is being shown
    float failT = 0.0f;
    bool shown = false;
    Vec3 center;
    int bx0 = 0, bz0 = 0, bx1 = 0, bz1 = 0; // room interior (beam tracing)
    Vec3 emitter, receiver; // mirrors
    std::vector<Vec3> beam; // traced beam points
    bool beamHits = false;
};

struct Chest
{
    int n = 0, room = -1;
    Vec3 pos;
    float yaw = 0.0f;
    bool opened = false;
    bool arena = false;   // in the boss arena: sealed until the boss is calmed
    bool key = false;     // holds the Dungeon Key
    float openT = 0.0f;   // lid animation 0..1
    uint32_t entity = 0;
};

struct Arena
{
    bool valid = false;
    float minX = 0, maxX = 0, minZ = 0, maxZ = 0, floorY = 0, topY = 0; // interior (block-space bounds)
    Vec3 center;
    bool Inside(const Vec3& p, float margin) const
    {
        return p.x > minX + margin && p.x < maxX - margin && p.z > minZ + margin && p.z < maxZ - margin &&
               p.y > floorY - 1.5f && p.y < topY + 1.0f;
    }
    Vec3 Clamp(const Vec3& p, float margin) const
    {
        return Vec3(::Clamp(p.x, minX + margin, maxX - margin), p.y, ::Clamp(p.z, minZ + margin, maxZ - margin));
    }
};

// A Surface dungeon ("hollow") carved under a monument's sealed rune door; built from a DungeonLayout.
struct Hollow
{
    DungeonLayout layout;
    DungeonPalette palette;
    Vec3 door;                            // feet position in front of the monument's sealed door
    int runeX = 0, runeY = 0, runeZ = 0;  // the glowing rune block of that door (found once loaded)
    bool runeFound = false;
    std::vector<ChunkCoord> chunks;       // chunks the layout touches
    std::vector<uint8_t> carved;          // per chunk: stamped into the loaded world
    bool Ready() const
    {
        for (uint8_t c : carved)
            if (!c) return false;
        return true;
    }
};

struct Site
{
    StructureInfo info;
    std::unique_ptr<Hollow> hollow;
    bool analysed = false, active = false, cleared = false;
    bool locked = false;  // the boss doors need a Dungeon Key
    std::vector<Room> rooms;
    std::vector<Door> doors;
    std::vector<Trap> traps;
    std::vector<Puzzle> puzzles;
    std::vector<Chest> chests;
    Arena arena;
    int bossRoom = -1;
    bool hasExit = false, hasEntrance = false;
    Vec3 exit, entrance;  // exit: beam in the arena (after the boss); entrance: the top of the stairs
    float exitCharge = 0.0f;
    bool Contains(const Vec3& p, float pad = 0.0f) const
    {
        return p.x >= info.minX - pad && p.x < info.maxX + 1 + pad && p.z >= info.minZ - pad && p.z < info.maxZ + 1 + pad &&
               p.y >= info.minY - pad && p.y < info.maxY + 1 + pad;
    }
    float DistXZ(const Vec3& p) const
    {
        const float dx = std::max({static_cast<float>(info.minX) - p.x, 0.0f, p.x - static_cast<float>(info.maxX + 1)});
        const float dz = std::max({static_cast<float>(info.minZ) - p.z, 0.0f, p.z - static_cast<float>(info.maxZ + 1)});
        return std::sqrt(dx * dx + dz * dz);
    }
};

// ---- Pooled hostile effects (boss attacks, hazards, darts) ----
struct Projectile
{
    Vec3 pos, vel;
    float life = 0.0f, radius = 0.3f, damage = 0.0f, gravity = 0.0f, knock = 6.0f, spin = 0.0f, homing = 0.0f;
    Fx style = Fx::Rock;
    bool alive = false;
    bool sprouts = false; // seed pods: a thorn eruption where they land
};
struct Eruption
{
    Vec3 pos;
    float radius = 1.2f, warn = 1.0f, warnMax = 1.0f, active = 0.0f, activeMax = 0.6f, damage = 0.0f;
    Fx style = Fx::Rock;
    bool alive = false, hit = false, fired = false;
};
struct Shockwave
{
    Vec3 c;
    float r = 0.0f, speed = 9.0f, maxR = 12.0f, damage = 0.0f;
    Fx style = Fx::Rock;
    bool alive = false, hit = false;
};
struct SweepBeam
{
    Vec3 origin;
    float angle = 0.0f, speed = 1.0f, len = 12.0f, warn = 1.0f, life = 2.0f, y = 0.45f, hitCd = 0.0f;
    int count = 1; // beams spread evenly around the origin
    Fx style = Fx::Prism;
    bool alive = false;
};

// ---- Bosses ----
enum class BossId : uint8_t
{
    Caves,   // Grumblestone the Burrowing Mole-King
    Crystal, // the Prism Warden
    Jungle,  // the Overgrown Colossus
    Magma,   // the Cinder Wyrm
    Dream,   // the Lullaby Moth Queen
    Sky,     // the Tempest Roc
    Count
};
enum class Attack : uint8_t
{
    None,
    Charge, // telegraphed dash (ground line), stunned when it hits a wall
    Slam,   // jump + landing shockwave ring (jump over it)
    Volley, // fan / lob of projectiles
    Erupt,  // telegraphed circles at the player that erupt
    Burrow, // dig under, trail, burst up under the player
    Beam,   // low sweeping beam around the boss (jump over it)
    Gust,   // wind waves that shove
    Summon, // minions via ICombat (falls back to Erupt)
    Dive    // flying: rise, mark the spot, dive onto it
};
struct BossDef
{
    BossId id;
    const char* tag;       // "boss.caves"
    const char* key;       // "caves" (trophy.<key>, relic_gear.<key>_*)
    const char* name;      // "Grumblestone"
    const char* title;     // "the Burrowing Mole-King"
    float hp, damage;
    float radius, height;
    bool flying;
    Fx proj, erupt;
    uint32_t glow;         // 0xRRGGBB
    const char* minion;    // ICombat species
    float speed;           // ground speed (blocks/s)
    Attack phases[3][5];   // attack pool per phase (None = unused)
};
const BossDef& GetBossDef(BossId id);
BossId BossForDimension(Dimension d);
bool BossFromTag(const std::string& tag, BossId& out);
} // namespace dungeon
