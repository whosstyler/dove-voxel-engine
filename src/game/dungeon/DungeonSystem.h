#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "game/AdventureApi.h"
#include "game/GameSystem.h"
#include "game/LifeSimApi.h"
#include "game/dungeon/DungeonTypes.h"

class DungeonSystem;

// Chests, levers, runes, braziers and mirrors: targetable entities that hand clicks and drawing back to the system.
class DungeonProp final : public Entity
{
public:
    enum class Type : uint8_t
    {
        Chest,
        Element // a puzzle element (lever / rune / brazier / mirror)
    };
    DungeonSystem* sys = nullptr;
    Type type = Type::Chest;
    int site = -1, index = -1, elem = -1;
    std::string label;

    void Update(GameContext& ctx, float dt) override { (void)ctx, (void)dt; }
    void Draw(const GameContext& ctx, RenderList& out) const override;
    bool Interact(GameContext& ctx) override;
    void OnHit(GameContext& ctx, const DamageInfo& dmg) override;
    std::string DisplayName() const override { return label; }
};

// ---------------------------------------------------------------------------------------------
// Brings the generated dungeons (StructureType::Dungeon, see DungeonLayout) to life:
//   - finds dungeons near the player (one 256-block cell per frame, cached), activates them within ~64 blocks;
//   - traps at "trap:<kind>:<n>" (spikes, darts, flames, a spinning blade, a rolling boulder), telegraphed;
//   - puzzles at "puzzle:<kind>:<n>" (plates, levers, lights-out braziers, rune sequences, mirrors) that open
//     sealed doors (world blocks, removed with dust and rumble);
//   - chests at "chest:<n>" with layer loot (the first one holds the Dungeon Key for the boss doors);
//   - one multi-phase boss per layer in the arena (sealed during the fight, title card, health bar, music);
//   - on the Surface: "hollows" carved under the sealed rune doors of temples / ruined towers (boss.caves).
// Implements IDungeon and offers NPC talk ("Dungeon rumours").
//
// Debug: VOXEL_DUNGEON_DEMO=boss|boss2|boss3 (teleport into the nearest arena, start the fight, force phase 2/3),
//        =traps, =puzzle (stand in the nearest trap / puzzle room); VOXEL_DUNGEON_BOSS=<tag> forces the boss.
// ---------------------------------------------------------------------------------------------
class DungeonSystem final : public GameSystem, public IDungeon, public INpcTalkProvider
{
public:
    const char* Name() const override { return "DungeonSystem"; }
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

    // IDungeon
    bool InDungeon(const Vec3& p) const override;
    bool InBossFight() const override { return m_fight.state == FightState::Fighting || m_fight.state == FightState::Intro; }

    // INpcTalkProvider
    void GetTalkOptions(GameContext& ctx, const NpcInfo& npc, std::vector<NpcTalkOption>& out) override;

    // ---- Services for the boss and the props ----
    dungeon::Projectile* SpawnProjectile();
    dungeon::Eruption* SpawnEruption(const Vec3& pos, float radius, float warn, float damage, dungeon::Fx style);
    dungeon::Shockwave* SpawnShockwave(const Vec3& c, float speed, float maxR, float damage, dungeon::Fx style);
    dungeon::SweepBeam* SpawnBeam();
    // Minions through ICombat; returns how many spawned (0 without a CombatSystem).
    int SpawnMinions(GameContext& ctx, const Vec3& at, int count);
    void OnBossPhase(GameContext& ctx, int phase);
    void ClearFx();
    void TouchProp(GameContext& ctx, DungeonProp& prop);
    void DrawProp(const GameContext& ctx, const DungeonProp& prop, RenderList& out) const;
    const dungeon::Arena* FightArena() const;
    float FightTime() const { return m_fight.t; }

private:
    enum class FightState : uint8_t
    {
        None,
        Intro,
        Fighting,
        Victory
    };
    struct Fight
    {
        FightState state = FightState::None;
        int site = -1;
        uint32_t boss = 0;          // entity id
        dungeon::BossId id = dungeon::BossId::Caves;
        float t = 0.0f;             // seconds since the fight started (or since victory)
        float hazardT = 0.0f;
        int phase = 1;
        float barHp = 1.0f, barTrail = 1.0f; // shown fractions (the trail lags behind)
        float phaseFlash = 0.0f;
    };

    // discovery / activation (DungeonSystem.cpp)
    bool Discover(GameContext& ctx, float reach); // scans one unscanned cell within reach; false when none is left
    void AddSite(const StructureInfo& s);
    void AddHollow(GameContext& ctx, const StructureInfo& monument, const StructureAnchor& door);
    void UpdateSites(GameContext& ctx, float dt);
    bool Analyse(GameContext& ctx, dungeon::Site& s);
    void Activate(GameContext& ctx, int siteIndex);
    void Deactivate(GameContext& ctx, int siteIndex);
    bool MeasureRoom(const World& w, dungeon::Room& r) const;
    void FindDoorways(const World& w, const dungeon::Site& s, const dungeon::Room& r, dungeon::Door::Role role,
                      int puzzle, std::vector<dungeon::Door>& out) const;
    int RoomBeyond(const dungeon::Site& s, const dungeon::Room& from, int side, float along) const;
    void UpdateDoors(GameContext& ctx, dungeon::Site& s, int siteIndex, float dt);
    bool DoorWantsClosed(const dungeon::Site& s, int siteIndex, const dungeon::Door& d) const;
    void SetDoorBlocks(GameContext& ctx, dungeon::Door& d, bool in);
    void DrawDoors(const GameContext& ctx, const dungeon::Site& s, int siteIndex, RenderList& out) const;
    void UpdateExit(GameContext& ctx, dungeon::Site& s, float dt);
    void OpenChest(GameContext& ctx, dungeon::Site& s, dungeon::Chest& c);
    void DrawChest(const GameContext& ctx, const dungeon::Site& s, const dungeon::Chest& c, bool highlight, float flash,
                   RenderList& out) const;
    std::string Flag(const dungeon::Site& s, char kind, int n) const;
    bool HasFlag(const std::string& f) const { return m_flags.count(f) != 0; }

    // hollows (DungeonHollow.cpp)
    void UpdateHollow(GameContext& ctx, dungeon::Site& s);
    void DrawHollowDoor(const GameContext& ctx, const dungeon::Site& s, RenderList& out) const;

    // traps (DungeonTraps.cpp)
    void BuildTrap(const dungeon::Site& s, const dungeon::Room& r, const std::string& kind, int n, dungeon::Trap& t) const;
    void UpdateTrap(GameContext& ctx, dungeon::Site& s, dungeon::Trap& t, float dt);
    void DrawTrap(const GameContext& ctx, const dungeon::Trap& t, RenderList& out) const;

    // puzzles (DungeonPuzzles.cpp)
    void BuildPuzzle(const dungeon::Site& s, const dungeon::Room& r, const std::string& kind, int n, dungeon::Puzzle& p) const;
    void UpdatePuzzle(GameContext& ctx, dungeon::Site& s, int siteIndex, dungeon::Puzzle& p, float dt);
    void TouchElement(GameContext& ctx, dungeon::Site& s, dungeon::Puzzle& p, int elem);
    void SolvePuzzle(GameContext& ctx, dungeon::Site& s, dungeon::Puzzle& p);
    void TraceBeam(dungeon::Puzzle& p) const;
    void DrawPuzzle(const GameContext& ctx, const dungeon::Puzzle& p, RenderList& out) const;
    void DrawElement(const GameContext& ctx, const dungeon::Puzzle& p, int elem, bool highlight, RenderList& out) const;

    // boss fight (DungeonSystem.cpp)
    void UpdateFight(GameContext& ctx, float dt);
    void StartFight(GameContext& ctx, int siteIndex);
    void EndFight(GameContext& ctx, bool victory);
    void Victory(GameContext& ctx, dungeon::Site& s);

    // effects (DungeonFx.cpp)
    void UpdateFx(GameContext& ctx, float dt);
    void DrawFx(const GameContext& ctx, RenderList& out) const;
    void HurtPlayer(GameContext& ctx, float damage, const Vec3& from, float knock);
    void Dust(GameContext& ctx, const Vec3& p, int count, uint32_t rgb, float spread);

    // items / loot (DungeonItems.cpp)
    void GiveLoot(GameContext& ctx, const dungeon::Site& s, const dungeon::Chest& c);
    void GiveBossDrops(GameContext& ctx, const dungeon::BossDef& def);

    // debug
    void UpdateDemo(GameContext& ctx);

    float Rand01()
    {
        m_rng ^= m_rng << 13, m_rng ^= m_rng >> 17, m_rng ^= m_rng << 5;
        return static_cast<float>(m_rng & 0xFFFFFFu) / 16777216.0f;
    }

    std::vector<std::unique_ptr<dungeon::Site>> m_sites; // current dimension (cleared on change)
    std::map<uint32_t, int> m_siteById;
    std::set<int64_t> m_scannedCells;
    std::vector<StructureInfo> m_scan; // reused scan buffer
    int m_lastSite = -1;               // site the player was inside last frame (entry banner)
    float m_bannerT = 1e9f;
    std::string m_bannerName, m_bannerSub;

    // saved
    std::set<uint32_t> m_cleared;    // dungeon ids whose boss was calmed
    std::set<std::string> m_flags;   // "<id>:c<n>" chest opened, "<id>:p<n>" puzzle solved, "<id>:k" boss door unlocked
    int m_bossesCalmed = 0;

    Fight m_fight;
    float m_victoryT = 1e9f;
    std::string m_victoryName;

    static constexpr int MAX_PROJECTILES = 96, MAX_ERUPTIONS = 48, MAX_WAVES = 8, MAX_BEAMS = 4;
    dungeon::Projectile m_proj[MAX_PROJECTILES];
    dungeon::Eruption m_erupt[MAX_ERUPTIONS];
    dungeon::Shockwave m_waves[MAX_WAVES];
    dungeon::SweepBeam m_beams[MAX_BEAMS];
    float m_hazardCd = 0.0f;

    float m_time = 0.0f;
    float m_exitCharge = 0.0f; // shown charge of the beam the player stands in
    uint32_t m_rng = 0xD06E0B5u;
    Vec3 m_playerPos;

    // debug demo
    std::string m_demo;
    std::string m_forceBoss;
    int m_demoStage = 0;
    int m_demoSite = -1;
    int m_frames = 0;
    float m_demoWait = 0.0f;
};
