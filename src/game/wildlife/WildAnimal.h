#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "game/Entity.h"
#include "game/Items.h"
#include "game/Rig.h"

class World;
class Player;

// ---------------------------------------------------------------------------------------------
// Land / air wildlife: one data-driven entity class (WildAnimal) with a per-species definition table and
// box-rigged models (WildlifeModels.cpp). Behaviour is a small state machine (WildAnimal.cpp); the
// WildlifeSystem owns spawning, flocks, feeding and the save data.
// ---------------------------------------------------------------------------------------------
namespace wildlife
{
enum class Model : uint8_t
{
    Deer,
    Fox,
    Rabbit,
    Squirrel,
    Bear,
    Koala,
    Panda,
    Penguin,
    Frog,
    Songbird,
    Gull,
    Owl,
    Bat,
    Butterfly,
    Dragonfly
};

enum class AState : uint8_t
{
    Idle,
    Wander,
    Graze,   // head down (deer / bear / rabbit nibble)
    Alert,   // frozen, ears up, watching the player
    Flee,
    Curious, // approaching the player (foxes)
    Sleep,
    Follow,  // befriended: trots after the player
    Eat,     // just fed
    Stand,   // bear on its hind legs
    Pounce,  // fox crouch + leap
    Sit,     // panda / fox sitting
    Roll,    // panda rolling
    Slide,   // penguin belly slide
    Swim,    // penguin / frog in water
    Climb,   // squirrel going up a trunk
    OnTree,  // squirrel / koala clinging to a trunk
    Descend, // coming down
    Perch,   // bird / owl sitting on a branch or the ground
    Fly,     // free flight
    Hang,    // bat on the ceiling
    Rest     // butterfly landed
};

struct Palette
{
    uint32_t c[6];
};

enum SpeciesFlags : uint8_t
{
    SF_NONE = 0,
    SF_DIURNAL = 1,   // sleeps / leaves at night
    SF_NOCTURNAL = 2, // sleeps / leaves by day
    SF_FLIER = 4,
    SF_AMPHIBIOUS = 8 // may enter water on its own
};

struct SpeciesDef
{
    const char* key;      // entity species key, e.g. "deer", "bird.robin"
    const char* name;     // display name
    const char* sound;    // sound base: "animal.deer" (+ ".call" / ".hurt" / ".happy"), "" = silent
    Model model;
    EntityKind kind;
    uint8_t flags;
    float radius, height;     // collision size at scale 1
    float walk, run;          // blocks / s
    float alertDist, fleeDist; // distances at which the player makes it look up / run (0 = never)
    float curiosity;          // 0..1 tendency to approach the player
    float callEvery;          // mean seconds between calls (0 = silent)
    int befriendFeeds;        // feeds until it trusts the player
    int cap;                  // max alive in the world
    const char* foods[4];     // liked item keys (nullptr terminated)
    Palette pal[3];           // colour variants
};

const SpeciesDef* FindSpecies(const std::string& key);
const SpeciesDef& SpeciesAt(int i);
int SpeciesCount();
int SpeciesIndex(const SpeciesDef* d);

// Species-level affinity (total feeds ever): saved, lowers shyness and the feeds needed to befriend.
int Affinity(const std::string& species);
void AddAffinity(const std::string& species, int n);
void SetAffinity(const std::string& species, int n);
void ClearAffinity();
void ForEachAffinity(void (*fn)(const std::string&, int, void*), void* user);

// One bird flock (flying across the sky). Maintained by the WildlifeSystem every frame.
struct FlockInfo
{
    int id = 0;
    Vec3 center, vel;
    Vec3 dir;       // unit xz travel direction
    float alt = 18.0f; // cruising height above the ground
    int count = 0;
};
const FlockInfo* FindFlock(int id);
std::vector<FlockInfo>& Flocks();
// Group alarm: when one member of a herd bolts the rest follow (indexed by WildAnimal::group).
void RaiseAlarm(int group, float time);
float LastAlarm(int group);

class WildAnimal : public Entity
{
public:
    const SpeciesDef* def = nullptr;
    uint8_t variant = 0;     // palette index
    uint8_t sex = 0;         // 1 = male (antlers)
    float scale = 1.0f;
    float animOff = 0.0f;    // random animation time offset
    uint32_t rng = 1;
    AState state = AState::Idle;
    float stateTimer = 0.0f;

    // ---- pose parameters, smoothed in Update and read by the models ----
    float walkPhase = 0.0f;  // radians, advances with distance travelled
    float moveAmt = 0.0f;    // 0..1 horizontal speed / run speed
    float runAmt = 0.0f;     // 0 walk .. 1 flat-out
    float lie = 0.0f;        // 0 standing .. 1 lying / curled up asleep
    float eatAmt = 0.0f;     // head down grazing / chewing
    float stand = 0.0f;      // bear / rabbit up on hind legs
    float sit = 0.0f;        // sitting upright (panda, fox, koala, penguin chill)
    float alertAmt = 0.0f;   // ears up, head high
    float crouch = 0.0f;     // fox pounce wind-up
    float air = 0.0f;        // 1 while airborne (hop stretch)
    float lookYaw = 0.0f;    // head turn relative to the body (rad)
    float lookPitch = 0.0f;
    float lookYawGoal = 0.0f, lookPitchGoal = 0.0f, lookTimer = 0.0f;
    float earFlick = 0.0f;   // 0..1 decaying twitch
    float tailWag = 0.0f;
    float blink = 0.0f;      // 0 open .. 1 closed
    float blinkTimer = 2.0f;
    float callAmt = 0.0f;    // beak open / throat puff / head up while calling
    float bodyPitch = 0.0f;  // rotX of the whole body (climbing -90deg, belly slide +90deg, flying dive)
    float bank = 0.0f;       // roll while turning in flight
    float wingPhase = 0.0f;  // radians
    float flap = 0.0f;       // 0 wings folded/glide .. 1 flapping hard
    float spin = 0.0f;       // roll around the body axis (panda roll)
    bool hanging = false;    // bat upside down

    // ---- behaviour ----
    Vec3 target;
    bool hasTarget = false;
    Vec3 home;
    float homeRadius = 0.0f; // 0 = free roaming
    float heading = 0.0f;    // flyers: travel direction yaw
    float speedNow = 0.0f;
    float altitude = 0.0f;   // flyers: cruising height above the ground
    float groundH = 0.0f;    // flyers: cached ground height under the animal
    float groundTimer = 0.0f;
    int friendship = 0;
    bool befriended = false;
    bool tame = false;       // never frightened (debug spawns)
    bool pinned = false;     // stays near home (debug spawns)
    bool forceRun = false;
    bool leaving = false;    // flyers: wrong time of day / weather, flies off and is removed
    float followTimer = 0.0f;
    float alertCool = 0.0f;
    float callTimer = 5.0f;
    float hopTimer = 0.0f;
    float lodAcc = 0.0f;
    int lodTick = 0;
    bool onGround = false, inWater = false;
    int group = 0;           // herd id (alarm sharing)
    int flockId = 0;
    float sleepTimer = 0.0f; // koala / fox nap scheduling
    float zTimer = 0.0f;     // Zzz particle cadence
    float stuckTimer = 0.0f;
    float breathTimer = 0.0f;
    // trunk climbing (squirrel / koala)
    int trunkX = 0, trunkZ = 0;
    float treeAng = 0.0f;    // angle around the trunk of the attach point
    float climbTop = 0.0f;   // y to climb to
    float groundY = 0.0f;    // y to come back down to
    // frog on a lily pad
    bool onPad = false;
    float padY = 0.0f;

    void Setup(const SpeciesDef* d, uint32_t seed, int variantIndex);

    void Update(GameContext& ctx, float dt) override;
    void Draw(const GameContext& ctx, RenderList& out) const override;
    bool Interact(GameContext& ctx) override;
    void OnHit(GameContext& ctx, const DamageInfo& dmg) override;
    std::string DisplayName() const override;

    // Feeding: true if `food` is liked (the caller then consumes one item).
    bool Likes(ItemId food) const;
    // Can be fed right now (not fleeing / flying away).
    bool Feedable() const;
    void Feed(GameContext& ctx);
    void Pet(GameContext& ctx);
    // Finds a climbable trunk near pos (a column of >= 4 logs).
    bool FindTrunk(const World& w, float radius, int& tx, int& tz, float& baseY, float& topY);
    // Spawn helper (squirrel / koala): puts the animal on a nearby trunk; false if there is none.
    bool PlaceOnTrunk(const World& w, float radius, bool high);
    // Initial states used by the spawner / debug hook.
    void SetPerch();
    void SetFlying();
    void SetBatHanging();
    void SetDebugState(AState s);
    // Whole-body scale-adjusted collision size.
    float HalfWidth() const { return def->radius * scale; }
    float Rnd() { rng = rng * 1664525u + 1013904223u; return static_cast<float>((rng >> 8) & 0xFFFFFF) / 16777216.0f; }
    float Rnd(float lo, float hi) { return lo + (hi - lo) * Rnd(); }
    float Time() const { return age + animOff; }

private:
    struct PlayerInfo
    {
        Vec3 pos, eye;
        float dist = 1e9f;   // horizontal distance
        float dy = 0.0f;
        Vec3 dirTo;          // unit xz towards the player
        float stealth = 1.0f; // multiplies the alert / flee distances
        float speed = 0.0f;
        bool sprint = false, sneak = false;
    };
    struct Env
    {
        float tod = 0.5f;
        bool night = false;
        float rain = 0.0f;
        bool winter = false;
        bool underground = false;
    };

    PlayerInfo ReadPlayer(const GameContext& ctx) const;
    bool WantsSleep(const Env& env) const;
    void UpdateCommon(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env);
    void UpdateLand(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env);
    void UpdateTree(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env);
    void UpdateFlyer(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env);
    void UpdateButterfly(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env);
    void UpdateBat(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env);
    void UpdateBird(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env);
    void UpdateOwl(GameContext& ctx, float dt, const PlayerInfo& pl, const Env& env);

    void Physics(GameContext& ctx, float dt, bool fly);
    bool WalkTo(GameContext& ctx, float dt, const Vec3& goal, float speed, bool avoidWater = true);
    void Brake(float dt, float rate);
    bool Hazard(const World& w, float yawDir, float ahead) const;
    bool PickWanderTarget(GameContext& ctx, float minR, float maxR);
    void LookAt(const Vec3& p, float dt, float rate);
    void LookAround(float dt, float amp);
    void StartFlee(GameContext& ctx, const PlayerInfo& pl);
    void StartClimb(int tx, int tz, float baseY, float topY, const PlayerInfo& pl);
    void SmoothPose(float dt);
    void Call(GameContext& ctx, const char* suffix = ".call");
    bool Unseen(const GameContext& ctx) const;
    void SetState(AState s, float timer);
    float StateIdleTime();

    float m_wantLie = 0.0f, m_wantEat = 0.0f, m_wantStand = 0.0f, m_wantSit = 0.0f, m_wantAlert = 0.0f, m_wantCrouch = 0.0f;
    float m_hopAir = 0.0f;
    float m_kinSpeed = 0.0f;   // climbing speed (kinematic movement, drives the limb cycle)
    float m_stuckCheck = 0.0f;
    float m_breath = 0.0f;
    bool m_trunkGoal = false;  // fleeing towards a trunk to climb
    float m_leapTimer = 0.0f;
    float m_nextSwitch = 0.0f;
    Vec3 m_lastPos;
};

// Models (WildlifeModels.cpp): appends the animal's boxes.
void DrawWildAnimal(const WildAnimal& a, std::vector<RenderBox>& out, int lod);

bool IsLogBlock(int blockId);
} // namespace wildlife
