#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "game/AdventureApi.h"
#include "game/GameSystem.h"
#include "game/LifeSimApi.h"
#include "game/combat/CombatItems.h"
#include "game/combat/Mob.h"

// ---------------------------------------------------------------------------------------------
// CombatSystem: fair, cozy-first combat.
//   * Player: 3-hit sword combo with a visible swing arc (wind-up / active / recovery), bow draw + arrows
//     (ammo.arrow), dodge roll (Ctrl while armed or near danger, or double-tap W/A/S/D) with i-frames,
//     crits, hit-stop, hit flash, screen shake, pooled impact sparks / light flashes, floating damage numbers,
//     knockback. Swinging also bats away incoming orbs and fireballs.
//   * Mobs (Mob.h): per-layer rosters, telegraphed attacks with ground decals, level scaling with depth.
//     The surface is peaceful by day; night mobs keep away from villages and the home and flee at dawn.
//     No ambient spawning inside dungeons (IDungeon::InDungeon).
//   * Gear: armor.* outfit + two charm.* slots, equipped by right-clicking the item or in the gear screen
//     (G, or "Ask about armour" at the blacksmith, who also forges for a small fee).
// Debug: VOXEL_COMBAT_DEMO=1 | telegraph | swing; VOXEL_SPAWN=slime,cave_bat@telegraph,... (states: idle move
//        telegraph attack hurt death) pins combat species in front of the camera and stops ambient spawning
//        (VOXEL_SPAWN_KEEP=1 keeps it).
// ---------------------------------------------------------------------------------------------
class CombatSystem : public GameSystem, public ICombat, public INpcTalkProvider
{
public:
    const char* Name() const override { return "CombatSystem"; }
    void RegisterContent() override;
    void Init(GameContext& ctx) override;
    void OnDimensionChanged(GameContext& ctx) override;
    void Update(GameContext& ctx, float dt) override;
    void OnEvent(GameContext& ctx, const GameEvent& e) override;
    bool OnUse(GameContext& ctx, UseAction& use) override;
    void CollectRender(const GameContext& ctx, RenderList& out) override;
    void DrawHud(const GameContext& ctx, UiDrawList& ui) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

    // ---- ICombat ----
    Entity* SpawnMob(GameContext& ctx, const std::string& species, const Vec3& feet, float level) override;
    void ImpactFx(GameContext& ctx, const Vec3& pos, uint32_t color, float strength) override;
    float PlayerAttackDamage(const GameContext& ctx) const override;
    float PlayerDefense(const GameContext& ctx) const override;

    // ---- INpcTalkProvider ----
    void GetTalkOptions(GameContext& ctx, const NpcInfo& npc, std::vector<NpcTalkOption>& out) override;

    // ---- services for mobs ----
    void SpawnShot(const Vec3& pos, const Vec3& vel, float damage, uint32_t rgb, int kind, float radius);
    void SpawnBeam(GameContext& ctx, const Vec3& a, const Vec3& b, float damage, uint32_t rgb, float life, float knockback);
    void DamageNumber(const Vec3& pos, float amount, bool crit, bool hurtPlayer);
    void Dust(GameContext& ctx, const Vec3& feet, float strength, uint32_t rgb = 0xC8B49A);
    void Poof(GameContext& ctx, const Combat::Mob& m);
    void FlashLight(const Vec3& pos, uint32_t rgb, float radius, float life);
    void OnMobHit(GameContext& ctx, Combat::Mob& m, float amount);
    void OnMobDeath(GameContext& ctx, Combat::Mob& m, bool byPlayer);

    // ---- gear ----
    ItemId Outfit() const { return m_outfit; }
    ItemId Charm(int i) const { return m_charms[i]; }
    bool HasCharm(Combat::CharmEffect e) const;
    // Moves an item from the inventory into its gear slot (the old one goes back). False if not gear.
    bool Equip(GameContext& ctx, ItemId id);
    // Slot 0 = outfit, 1..2 = charms. Returns the item to the inventory.
    void Unequip(GameContext& ctx, int slot);
    void OpenGear(GameContext& ctx, bool forge);
    // Called by the gear screen when it closes (so the same G press doesn't reopen it).
    void NoteGearClosed() { m_gearClosed = m_time; }
    float CritChance() const;
    int Kills(const std::string& species) const;

private:
    // player combat
    void UpdateSword(GameContext& ctx, float dt);
    void StartSwing(GameContext& ctx);
    void SwingHit(GameContext& ctx);
    void UpdateBow(GameContext& ctx, float dt);
    void FireArrow(GameContext& ctx);
    void UpdateDodge(GameContext& ctx, float dt);
    void StartDodge(GameContext& ctx, const Vec3& dir);
    bool HitEntity(GameContext& ctx, Entity& e, float amount, float knockback, const Vec3& from, bool crit, uint32_t sparkRgb);
    // projectiles / fx
    void UpdateArrows(GameContext& ctx, float dt);
    void UpdateShots(GameContext& ctx, float dt);
    void UpdateFx(GameContext& ctx, float dt);
    void DrawSwingArc(const GameContext& ctx, RenderList& out) const;
    void DrawBowDraw(const GameContext& ctx, RenderList& out) const;
    void DrawDecals(const GameContext& ctx, RenderList& out) const;
    void DrawProjectiles(const GameContext& ctx, RenderList& out) const;
    // spawning
    void UpdateSpawning(GameContext& ctx, float dt);
    bool TrySpawn(GameContext& ctx);
    bool FindSpawnSpot(GameContext& ctx, int x, int z, float nearY, bool openSky, Vec3& out) const;
    bool NearSafeZone(const GameContext& ctx, const Vec3& p) const;
    void RefreshSafeZones(GameContext& ctx);
    float DepthLevel(const GameContext& ctx, const Vec3& p) const;
    bool InDungeon(const GameContext& ctx, const Vec3& p) const;
    // debug
    void RunDebug(GameContext& ctx);
    void DebugSpawnEnv(GameContext& ctx);
    Vec3 DebugGround(GameContext& ctx, float x, float z, float y) const;

    float Rnd()
    {
        m_rng = m_rng * 1664525u + 1013904223u;
        return static_cast<float>((m_rng >> 8) & 0xFFFFFF) / 16777216.0f;
    }

    // ---- sword ----
    int m_combo = 0;          // 0..2 swing of the combo now playing
    float m_swingT = -1.0f;   // seconds into the current swing (< 0 = none)
    float m_swingDur = 0.36f;
    bool m_swingHitDone = false;
    bool m_swingQueued = false;
    float m_comboTimer = 0.0f; // time since the last swing ended (combo resets after a pause)
    float m_hitStop = 0.0f;
    ItemId m_lastHeld = ITEM_NONE;
    // ---- bow ----
    bool m_drawing = false;
    float m_draw = 0.0f;       // 0..1 charge
    float m_noArrowToast = 0.0f;
    // ---- dodge ----
    float m_dodgeT = -1.0f;
    float m_dodgeCd = 0.0f;
    Vec3 m_dodgeDir{0, 0, 1};
    float m_tapTime[4] = {-9, -9, -9, -9};
    float m_dustTimer = 0.0f;
    bool m_prevCtrl = false;
    float m_calm = 0.0f;       // seconds since the player last took or dealt damage
    bool m_nextCrit = false;   // crit flag for the damage number of the hit being applied

    // ---- pools ----
    struct Arrow
    {
        Vec3 pos, vel;
        float damage = 0, life = 0;
        bool active = false, stuck = false, crit = false;
    };
    struct Shot
    {
        Vec3 pos, vel;
        float damage = 0, life = 0, radius = 0.3f;
        uint32_t rgb = 0xFFFFFF;
        int kind = 0;
        bool active = false;
    };
    struct BeamFx
    {
        Vec3 a, b;
        float damage = 0, life = 0, maxLife = 0, knockback = 4.0f;
        uint32_t rgb = 0xFFFFFF;
        bool active = false, hit = false;
    };
    struct Number
    {
        Vec3 pos, vel;
        float value = 0, life = 0;
        bool crit = false, player = false, active = false;
    };
    struct Flash
    {
        Vec3 pos;
        float color[3] = {};
        float radius = 4, life = 0, maxLife = 0;
    };
    std::array<Arrow, 48> m_arrows{};
    std::array<Shot, 40> m_shots{};
    std::array<BeamFx, 8> m_beams{};
    std::array<Number, 48> m_numbers{};
    std::array<Flash, 12> m_flashes{};
    size_t m_arrowCursor = 0, m_shotCursor = 0, m_numberCursor = 0, m_flashCursor = 0;
    std::vector<Entity*> m_query; // reused scratch for entity queries

    // ---- gear ----
    ItemId m_outfit = ITEM_NONE;
    ItemId m_charms[2] = {ITEM_NONE, ITEM_NONE};
    std::unordered_map<std::string, int> m_kills;
    float m_gearClosed = -9.0f;

    // ---- spawning ----
    struct Zone
    {
        int minX, minZ, maxX, maxZ;
    };
    std::vector<Zone> m_zones;
    std::unordered_set<int64_t> m_zoneCells;
    std::unordered_set<uint32_t> m_zoneIds;
    float m_spawnTimer = 3.0f;
    float m_zoneTimer = 0.0f;
    float m_dawnTimer = 0.0f;
    bool m_ambient = true;

    // ---- debug ----
    int m_demo = 0;            // 0 off, 1 demo, 2 telegraph, 3 swing
    bool m_debugDone = false;
    bool m_spawnEnvDone = false;
    int m_frames = 0;
    bool m_swingFrozen = false;
    float m_demoFx = 0.0f;
    uint32_t m_demoTarget = 0;

    uint32_t m_rng = 0xC0FFEEu;
    float m_time = 0.0f;
};
