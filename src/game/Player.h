#pragma once
#include <cstdint>
#include <string>

#include "core/MathTypes.h"
#include "world/Block.h"

class World;
class ParticleSystem;

// Per-frame input collected by the window (main.cpp). Key indices are Win32 virtual-key codes.
struct InputState
{
    bool keyDown[256] = {};
    bool keyPressed[256] = {}; // went down this frame (no auto-repeat)
    float mouseDX = 0.0f;      // raw mouse counts this frame (0 unless the mouse is captured)
    float mouseDY = 0.0f;      // positive = mouse moved down
    bool mouseDown[3] = {};    // left, right, middle
    bool mousePressed[3] = {};
    int wheelSteps = 0; // +1 per notch away from the user
    bool captured = false;
    float mouseX = 0.0f, mouseY = 0.0f; // cursor position in client pixels (meaningful while not captured)
    std::string typed;                   // characters typed this frame (text fields)
};

// Things the player did that make a sound (consumed by the audio system through a cursor).
enum class PlayerEventType : uint8_t
{
    Footstep, // block = surface walked on (Water while wading/swimming)
    Land,     // touched the ground after a fall; strength 0..1
    Break,    // block = what was broken
    Place,    // block = what was placed
    Splash    // entered water; strength 0..1
};

struct PlayerEvent
{
    PlayerEventType type = PlayerEventType::Footstep;
    BlockId block = BlockId::Air;
    Vec3 pos;            // world position of the sound
    float strength = 1.0f;
};

// First-person player: walking/sprinting/jumping with AABB collision, swimming, fly mode (debug, F6),
// voxel raycast targeting. Breaking/placing is driven by Game (items, tools, systems) through
// BreakTarget / PlaceAtTarget.
class Player
{
public:
    // Places the player on dry ground near column (x, z). Chunks there must be loaded.
    void Spawn(const World& world, int x, int z);
    // Directly sets the pose (feet position), e.g. from the --cam command-line option.
    void SetPose(const Vec3& feet, float yaw, float pitch, bool flying);
    void Update(World& world, ParticleSystem& particles, const InputState& input, float dt);

    Vec3 Position() const { return m_pos; } // feet (bottom centre of the AABB)
    Vec3 EyePosition() const;               // includes bobbing
    float Yaw() const { return m_yaw; }
    float Pitch() const { return m_pitch; }
    float FovY() const { return m_fov; } // radians, widens while sprinting / flying fast
    bool IsFlying() const { return m_flying; }
    bool IsEyeUnderwater(const World& world) const;

    bool HasTarget() const { return m_hasTarget; }
    int TargetX() const { return m_target[0]; }
    int TargetY() const { return m_target[1]; }
    int TargetZ() const { return m_target[2]; }
    // Copies the events pushed since `cursor` (an opaque counter, start at 0) into out; advances cursor.
    // Events older than the internal ring (EVENT_RING) are dropped.
    int CopyEventsSince(uint32_t& cursor, PlayerEvent* out, int maxCount) const;
    int TargetNormalX() const { return m_targetNormal[0]; }
    int TargetNormalY() const { return m_targetNormal[1]; }
    int TargetNormalZ() const { return m_targetNormal[2]; }
    float TargetDistance() const { return m_targetDist; }
    Vec3 LookDir() const { return ForwardFromYawPitch(m_yaw, m_pitch); }
    Vec3 Velocity() const { return m_vel; }
    bool OnGround() const { return m_onGround; }
    bool IsInWater() const { return m_inWater; }
    bool IsSprinting() const { return m_sprinting; }
    void SetFlying(bool on) { m_flying = on; }

    // Breaks the targeted block (no tool rules: callers decide). Returns the broken block, Air if none.
    BlockId BreakTarget(World& world, ParticleSystem& particles);
    // Places `block` against the targeted face. False if there is no target, the cell is occupied or the
    // block would intersect the player.
    bool PlaceAtTarget(World& world, BlockId block, uint8_t meta = 0);
    // Locks movement and look (modal UI, dialogue, cutscenes, sleeping). Physics keeps running.
    void SetInputLocked(bool locked) { m_inputLocked = locked; }
    bool InputLocked() const { return m_inputLocked; }
    void ApplyImpulse(const Vec3& dv) { m_vel += dv; }
    // Walk/sprint speed multiplier (tools, buffs, mud, dodge); reset by the caller.
    void SetSpeedMultiplier(float m) { m_speedMul = m; }
    void SetYawPitch(float yaw, float pitch);
    // Pushes a sound/feedback event (read by audio through CopyEventsSince).
    void PostEvent(PlayerEventType type, BlockId block, const Vec3& pos, float strength) { PushEvent(type, block, pos, strength); }

private:
    Vec3 m_pos{0, 100, 0};
    Vec3 m_vel{};
    float m_yaw = 0.0f;
    float m_pitch = 0.0f;
    float m_fov = 70.0f * PI / 180.0f;
    bool m_flying = false;
    bool m_onGround = false;
    bool m_inWater = false;
    bool m_sprinting = false;
    float m_bobPhase = 0.0f;
    float m_bobAmount = 0.0f;
    float m_landDip = 0.0f;     // eye drop after landing, eases back to 0
    float m_stepAccum = 0.0f;   // distance walked since the last footstep
    bool m_prevOnGround = false;
    static constexpr int EVENT_RING = 32;
    PlayerEvent m_events[EVENT_RING];
    uint32_t m_eventCount = 0;
    void PushEvent(PlayerEventType type, BlockId block, const Vec3& pos, float strength);
    float m_time = 0.0f;
    bool m_hasTarget = false;
    int m_target[3] = {};
    int m_targetNormal[3] = {};
    float m_targetDist = 0.0f;
    bool m_inputLocked = false;
    float m_speedMul = 1.0f;
};
