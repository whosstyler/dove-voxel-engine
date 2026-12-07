#pragma once
#include <cstdint>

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

// First-person player: walking/sprinting/jumping with AABB collision, swimming, fly mode (F),
// block breaking (LMB) / placing (RMB) / pick (MMB) via voxel raycast, hotbar (1-9, wheel).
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
    BlockId HeldBlock() const;
    BlockId HotbarBlock(int slot) const; // slot 0..8
    int HotbarSlot() const { return m_slot; }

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
    float m_breakCooldown = 0.0f;
    float m_placeCooldown = 0.0f;
    float m_lastJumpPress = -10.0f; // for double-tap space to toggle flying
    float m_time = 0.0f;
    bool m_hasTarget = false;
    int m_target[3] = {};
    int m_targetNormal[3] = {};
    int m_slot = 0;
};
