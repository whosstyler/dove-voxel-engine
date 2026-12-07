#pragma once
#include <cstdint>
#include <string>

#include "game/Entity.h"
#include "game/dungeon/DungeonTypes.h"

class DungeonSystem;

// One layer guardian (see BossDef). A box-modelled, multi-phase boss living inside its arena:
//   Intro (emerges / descends, roars) -> Move -> Windup (telegraph) -> Act -> Recover -> Move ...
//   at 66% / 33% health: Shift (roar, invulnerable, angrier look, new attacks; the system starts the arena hazard);
//   at 0: Dying (a few seconds of flashing, then Dead: the system celebrates and removes it).
// Attacks spawn pooled effects through DungeonSystem (projectiles, eruptions, shockwaves, sweeping beams).
class BossEntity final : public Entity
{
public:
    BossEntity(DungeonSystem* sys, dungeon::BossId id, const dungeon::Arena& arena);

    void Update(GameContext& ctx, float dt) override;
    void Draw(const GameContext& ctx, RenderList& out) const override;
    void OnHit(GameContext& ctx, const DamageInfo& dmg) override;
    std::string DisplayName() const override;

    const dungeon::BossDef& Def() const { return *m_def; }
    int Phase() const { return m_phase; }
    bool IsDying() const { return m_state == St::Dying || m_state == St::Dead; }
    bool IsDead() const { return m_state == St::Dead; }
    // Debug: start in phase 2 / 3 (health set to match).
    void ForcePhase(GameContext& ctx, int phase);

private:
    enum class St : uint8_t
    {
        Intro,
        Move,
        Windup,
        Act,
        Recover,
        Shift,
        Burrowed,
        Dying,
        Dead
    };

    void Enter(St s, float dur);
    dungeon::Attack PickAttack();
    void BeginAttack(GameContext& ctx);
    void StartAct(GameContext& ctx);
    void UpdateAct(GameContext& ctx, float dt, const Vec3& pp);
    void UpdateMove(float dt, const Vec3& pp);
    void UpdateSegments();
    void FireVolley(GameContext& ctx, int shot, const Vec3& pp);
    void Impact(GameContext& ctx, float waveR, float dmgK, float shake);
    void Shoot(const Vec3& from, const Vec3& vel, dungeon::Fx style, float radius, float damage, float gravity, float life,
               float homing = 0.0f, bool sprouts = false);
    void Burst(GameContext& ctx, int type, const Vec3& p, int count, uint32_t rgb, float speed, float size, float life,
               float up, float spread);
    bool Invulnerable() const;
    bool Flies() const { return m_def->flying; }
    float BaseHover() const;
    Vec3 Mouth() const;
    float Dmg(float k) const { return m_def->damage * k; }
    float Rand();

    // models
    void DrawMole(RenderList& out, float t) const;
    void DrawWarden(RenderList& out, float t) const;
    void DrawColossus(RenderList& out, float t) const;
    void DrawWyrm(RenderList& out, float t) const;
    void DrawMoth(RenderList& out, float t) const;
    void DrawRoc(RenderList& out, float t) const;
    void DrawTelegraphs(RenderList& out, float t) const;

    DungeonSystem* m_sys = nullptr;
    const dungeon::BossDef* m_def = nullptr;
    dungeon::Arena m_arena;

    St m_state = St::Intro;
    float m_t = 0.0f, m_dur = 2.8f, m_time = 0.0f;
    dungeon::Attack m_atk = dungeon::Attack::None, m_lastAtk = dungeon::Attack::None;
    int m_phase = 1;
    Vec3 m_target, m_dir, m_from;
    int m_shots = 0, m_fired = 0;
    bool m_did = false;
    float m_hover = 0.0f, m_hoverTarget = 0.0f, m_lift = 0.0f, m_sink = 1.0f;
    float m_walk = 0.0f, m_flap = 0.0f, m_rage = 0.0f, m_roar = 0.0f, m_pose = 0.0f, m_stun = 0.0f, m_clink = 0.0f;
    float m_contactCd = 0.0f, m_orbit = 0.0f, m_fxT = 0.0f;
    bool m_charging = false;
    uint32_t m_rng = 0x51A7E5u;
    static constexpr int SEGS = 11;
    Vec3 m_seg[SEGS];
};
