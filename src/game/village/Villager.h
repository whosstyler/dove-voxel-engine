#pragma once
#include <string>
#include <vector>

#include "game/Entity.h"
#include "game/village/VillageTypes.h"

// ---------------------------------------------------------------------------------------------
// A villager in the world: a box-rigged chibi (VillagerModel.cpp) that walks the routes VillageSystem gives it,
// then performs the activity it was sent for (stand, work, sit on a bench, sleep in bed, tend the farm, eat).
// The system owns the schedule and progress; the entity only moves, animates and reacts.
// ---------------------------------------------------------------------------------------------
namespace village
{
enum class Act : uint8_t
{
    Idle,  // stand around, look about
    Work,  // role-specific busy pose (hammer, cup, book, clipboard...)
    Sit,   // on seatPos (bench top)
    Sleep, // in bed at seatPos
    Farm,  // watering / weeding
    Eat,   // snack in hand
    Chat   // facing a chat partner, talking
};

enum class Emote : uint8_t
{
    None,
    Exclaim, // "!"
    Heart,
    Music,   // humming
    Dots,    // "..."
    Zzz,
    Sweat,
    Question,
    Angry,
    Star
};

enum class WorkProp : uint8_t
{
    None,
    Hammer,
    Cup,
    Book,
    Clipboard,
    Fish,
    Yarn,
    Crate,
    WateringCan,
    Snack
};

class Villager : public Entity
{
public:
    Villager(int npcIndex, const NpcProfile& p);

    void Update(GameContext& ctx, float dt) override;
    void Draw(const GameContext& ctx, RenderList& out) const override;
    bool Interact(GameContext& ctx) override;
    void OnHit(GameContext& ctx, const DamageInfo& dmg) override;
    std::string DisplayName() const override { return name; }

    // ---- driven by VillageSystem ----
    // Walk through `pts` (feet positions), then do `act`. actPos: seat / bed position for Sit / Sleep;
    // faceYaw (if hasYaw) is the facing on arrival.
    void SetRoute(std::vector<Vec3> pts, Act act, const Vec3& actPos, float faceYaw, bool hasYaw);
    bool Travelling() const { return routeIdx < route.size(); }
    bool Settled() const { return !Travelling() && current == goalAct; }
    // Face `target` and animate talking for `seconds` (refreshed every frame while a dialogue is open).
    void TalkTo(const Vec3& target, float seconds);
    void Wave(const Vec3& target);
    void ShowEmote(Emote e, float seconds);
    void Celebrate(int reaction); // gift reaction: -1..2 (hop, hearts, sulk)

    int npc = -1; // index into VillageSystem's records
    std::string name;
    Personality personality = Personality::Cheerful;
    Look look;
    WorkProp workProp = WorkProp::None;
    bool pinned = false;   // debug demo: no movement, fixed pose
    bool umbrella = false; // set by the system (rain outdoors)
    bool lantern = false;  // night outdoors
    bool emitLight = false; // lantern casts a point light (nearest few only)
    bool indoors = false;

    // ---- state ----
    std::vector<Vec3> route;
    size_t routeIdx = 0;
    Act goalAct = Act::Idle, current = Act::Idle;
    Vec3 actPos, standPos;
    float faceYaw = 0.0f;
    bool hasFaceYaw = false;
    uint32_t chatPartner = 0; // entity id while chatting
    Vec3 chatTarget;

    // ---- animation (read by the model) ----
    float walkPhase = 0.0f, moveAmt = 0.0f;
    float sitAmt = 0.0f, lieAmt = 0.0f, talkAmt = 0.0f, waveAmt = 0.0f, workAmt = 0.0f, eatAmt = 0.0f, farmAmt = 0.0f;
    float mouth = 0.0f, blink = 1.0f, happy = 0.0f, sulk = 0.0f, hop = 0.0f, flinch = 0.0f;
    float lookYaw = 0.0f, headTilt = 0.0f;
    float umbrellaAmt = 0.0f, lanternAmt = 0.0f;
    Emote emote = Emote::None;
    float emoteTimer = 0.0f;
    float distToPlayer = 0.0f;

private:
    void Animate(GameContext& ctx, float dt, float speed);
    float m_talkTimer = 0.0f, m_waveTimer = 0.0f, m_blinkTimer = 2.0f, m_lookTimer = 1.0f, m_lookGoal = 0.0f;
    Vec3 m_talkTarget;
    float m_stuckTimer = 0.0f, m_wallTimer = 0.0f, m_progressTimer = 0.0f;
    float m_bestDist = 1e9f;
    float m_accum = 0.0f;
    int m_frame = 0;
    float m_celebrate = 0.0f;
    int m_reaction = 0;
    bool m_leaving = false; // easing out of a seat / bed before following the route
};

// Appends the villager's boxes (and lantern light). lod 0 = full detail (< 18 blocks), 1 = medium, 2 = far.
void DrawVillager(const Villager& v, RenderList& out, int lod, float nightLight);
// Paints a 64x64 portrait (front view of the head and shoulders) for the dialogue box.
void PaintPortrait(const NpcProfile& p, std::vector<uint32_t>& rgba, int size);
} // namespace village
