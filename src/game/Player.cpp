// STUB - replaced by the gameplay agent.
#include "game/Player.h"

#include "game/Particles.h"
#include "world/World.h"

void Player::Spawn(const World& world, int x, int z)
{
    m_pos = Vec3(x + 0.5f, static_cast<float>(world.GetSurfaceHeight(x, z) + 1), z + 0.5f);
}
void Player::SetPose(const Vec3& feet, float yaw, float pitch, bool flying)
{
    m_pos = feet;
    m_yaw = yaw;
    m_pitch = pitch;
    m_flying = flying;
}
void Player::Update(World&, ParticleSystem&, const InputState&, float) {}
Vec3 Player::EyePosition() const { return m_pos + Vec3(0.0f, 1.62f, 0.0f); }
bool Player::IsEyeUnderwater(const World&) const { return false; }
BlockId Player::HeldBlock() const { return BlockId::Stone; }
