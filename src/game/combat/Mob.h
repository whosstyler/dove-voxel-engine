#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "game/Entity.h"

class CombatSystem;

// ---------------------------------------------------------------------------------------------
// Hostile mobs: a species table (MobDef) and one Entity class with a readable state machine
//   Spawn -> Idle/Wander -> Chase -> Telegraph (wind-up pose + ground decal, target locked) -> Attack -> Recover
// plus Hurt (stagger), Flee (dawn on the surface) and Death (squash + poof). Every attack is telegraphed and
// aimed at where the player WAS when the wind-up began, so a step or a dodge roll always avoids it.
// Models live in MobModels.cpp (cute box rigs facing +Z, feet at y = 0).
// ---------------------------------------------------------------------------------------------
namespace Combat
{
enum class MobBody : uint8_t
{
    Walker, // walks, steps up ledges, jumps small gaps
    Hopper, // moves in little hops (slimes)
    Flyer,  // flaps around at a cruising height (bats, hawks)
    Floater,// hovers and bobs (wisps, jellies, imps, clouds)
    Rooted  // never moves (vine snapper)
};

enum class MobAttack : uint8_t
{
    Hop,   // leaps onto a marked ring
    Lunge, // dashes / snaps along a marked lane
    Slam,  // ground slam: ring around itself
    Pulse, // puff / spore / gust burst: ring around itself
    Shoot, // slow orb / fireball at the player's position
    Beam,  // a marked line, then a short beam along it
    Dive,  // swoops along a marked lane
    Blink  // fades, reappears beside the player, then swipes a ring
};

enum class MobModel : uint8_t
{
    Slime, Wisp, Spider, Bat, Crab, Mushroom, Golem, Prism, Snapper, Guardian, Imp, Shade, Jelly, Hawk, Cloud
};

struct MobDrop
{
    const char* item = nullptr;
    float chance = 0.0f;
    int minN = 1, maxN = 1;
};

struct MobDef
{
    const char* key;
    const char* name;
    MobModel model;
    MobBody body;
    MobAttack attack;
    float radius, height, scale;
    float hp, damage, speed;
    float aggro, range;                 // aggro radius, distance at which it starts an attack
    float telegraph, attackTime, recover, cooldown;
    float area;                         // ring radius / lane width / lunge length (per attack kind)
    float hover;                        // flyers: cruising height above the ground
    float knockback;                    // dealt to the player
    float poise;                        // 0..1: 1 = never staggered while winding up / attacking
    int element;                        // DamageInfo element of its attacks
    uint32_t c[5];                      // palette (sRGB RGBA8)
    uint32_t glow;                      // 0xRRGGBB point light (0 = none)
    uint32_t fx;                        // 0xRRGGBB impact / telegraph tint
    MobDrop drops[2];
    const char* split;                  // species spawned (x2) on death, or null
};

const MobDef* FindMob(const std::string& key);
int MobCount();
const MobDef& MobAt(int i);

enum class MobState : uint8_t
{
    Spawn, Idle, Wander, Chase, Telegraph, Attack, Recover, Hurt, Flee, Death
};

class Mob : public Entity
{
public:
    Mob();
    ~Mob() override;

    void Setup(const MobDef* d, float lvl, CombatSystem* sys, uint32_t seed);
    void Update(GameContext& ctx, float dt) override;
    void Draw(const GameContext& ctx, RenderList& out) const override;
    void OnHit(GameContext& ctx, const DamageInfo& dmg) override;
    std::string DisplayName() const override;

    void StartFlee();
    // Debug: pins the mob in place showing `s` (telegraph / attack poses frozen mid-way).
    void PinState(GameContext& ctx, MobState s);
    bool Dying() const { return state == MobState::Death; }
    bool Hostile() const { return state != MobState::Death && state != MobState::Flee && state != MobState::Spawn; }
    // Telegraph geometry for the decals (valid while state == Telegraph).
    float TelegraphProgress() const;

    const MobDef* def = nullptr;
    CombatSystem* sys = nullptr;
    float level = 1.0f;
    float damage = 5.0f;
    MobState state = MobState::Spawn;
    float stateTime = 0.0f;
    float attackCd = 1.0f;
    float hitStop = 0.0f;
    float anim = 0.0f;          // animation clock
    float walkPhase = 0.0f, moveAmt = 0.0f;
    float blink = 0.0f, blinkTimer = 2.0f;
    float hpBarTimer = 0.0f;    // > 0: health bar shown
    float fade = 0.0f;          // 0..1 visibility (spawn-in, flee-out, shade blink)
    float squash = 0.0f;        // landing squash (hoppers)
    bool aggro = false;
    bool nightSpawn = false;    // surface night mob: flees at dawn
    bool pinned = false;        // debug: no AI, no physics
    bool hitPlayer = false;     // this attack already connected
    bool onGround = false;
    bool blinked = false;
    float pinnedT = 0.0f;       // pinned telegraph / attack progress
    Vec3 home;
    Vec3 wanderTo;
    float wanderTimer = 0.0f;
    float hopTimer = 0.5f;
    float lostTimer = 0.0f;
    float calmTimer = 0.0f;
    Vec3 target;                // locked attack point (feet)
    Vec3 aimDir{0, 0, 1};       // locked attack direction (unit, horizontal for lanes)
    Vec3 attackStart;
    float lockedYaw = 0.0f;
    uint32_t seed = 1;

    static std::vector<Mob*>& Registry();

private:
    void Think(GameContext& ctx, float dt);
    void BeginTelegraph(GameContext& ctx);
    void BeginAttack(GameContext& ctx);
    void UpdateAttack(GameContext& ctx, float dt);
    void Move(GameContext& ctx, float dt, const Vec3& desired, float rate);
    void FaceTowards(const Vec3& p, float dt, float rate = 8.0f);
    void Die(GameContext& ctx, bool byPlayer);
    void TryHurtPlayer(GameContext& ctx, float dmgScale = 1.0f);
    float Rnd();
    uint32_t m_rng = 1;
};

// Draws a mob (MobModels.cpp). lod 0 near .. 2 far.
void DrawMobModel(const Mob& m, std::vector<RenderBox>& out, int lod);
} // namespace Combat
