#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "game/GameSystem.h"
#include "game/LifeSimApi.h"
#include "game/village/Villager.h"
#include "ui/UiDraw.h"

// ---------------------------------------------------------------------------------------------
// VillageSystem: finds Village structures near the player, generates their villagers (NpcGen.cpp), runs their
// daily schedules (wake, work, lunch, plaza evenings, bed; indoors in bad weather), spawns / despawns the
// Villager entities within ~64 blocks, handles talking (dialogue, gifts, heart scenes, letters), friendship,
// floating name tags and the village music mood. Implements INpcDirectory for the other life-sim systems.
//
// Debug: VOXEL_VILLAGE_DEMO=1 lines the nearest village's villagers up in front of the camera in varied poses;
// VOXEL_OPEN_SCREEN=demo_npc opens a talk with the nearest villager, demo_gift opens the gift picker.
// ---------------------------------------------------------------------------------------------
namespace village
{
class VillageSystem : public GameSystem, public INpcDirectory
{
public:
    const char* Name() const override { return "VillageSystem"; }
    void RegisterContent() override;
    void Init(GameContext& ctx) override;
    void OnDimensionChanged(GameContext& ctx) override;
    void Update(GameContext& ctx, float dt) override;
    bool OnUse(GameContext& ctx, UseAction& use) override;
    void DrawHud(const GameContext& ctx, UiDrawList& ui) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

    // INpcDirectory
    void GetNpcs(std::vector<NpcInfo>& out) const override;
    bool GetNpc(const std::string& key, NpcInfo& out) const override;
    void AddFriendship(GameContext& ctx, const std::string& key, int points) override;
    uint32_t VillageAt(const Vec3& p) const override;

    // Opens the talk dialogue with villager record `npc` (RMB on a villager). False if it cannot talk now.
    bool BeginTalk(GameContext& ctx, int npc);

private:
    enum class Goal : uint8_t
    {
        None,
        Sleep,
        HomeIdle,
        Work,
        Wander,
        Bench,
        Well,
        Farm,
        Lunch,
        Cafe
    };
    struct Building
    {
        bool ready = false;
        Vec3 doorOut, doorIn, inside, inDir;
    };
    struct Spot
    {
        Vec3 stand;          // where the route ends
        Vec3 actPos;         // seat / bed for Sit / Sleep
        Act act = Act::Idle;
        float yaw = 0.0f;
        bool hasYaw = false;
        int building = -1;   // index into VillageRec::buildings when the spot is indoors
        bool valid = false;
    };
    struct VillageRec
    {
        StructureInfo info;
        Dimension dim = Dimension::Surface;
        Vec3 center;      // the well (plaza centre)
        std::vector<int> npcs;
        std::vector<std::string> buildingNames;
        std::vector<Building> buildings;
        std::vector<int> benchOwner; // per bench anchor index: npc or -1
        std::vector<StructureAnchor> benches;
        int FindBuilding(const std::string& anchor) const;
    };
    struct NpcRec
    {
        NpcProfile prof;
        int village = -1;
        bool generated = false;
        // progress (saved)
        int friendship = 0;
        bool met = false;
        int lastTalkDay = -1, lastGiftDay = -1;
        uint8_t scenes = 0;
        // runtime
        uint32_t entityId = 0;
        Vec3 pos;
        bool present = false;
        UiImage portrait;
        bool portraitReady = false;
        Goal goal = Goal::None;
        int goalParam = -1;
        Spot spot;
        int inside = -1; // building index the villager is in (or heading into)
        float thinkTimer = 0.0f;
        float greetCooldown = 0.0f;
        float fxTimer = 0.0f;
        int lastStrike = 0;
    };
    struct Letter
    {
        uint32_t serial = 0;
        std::string from, text;
        bool heart = false;
    };
    struct Pending
    {
        int npc = -1;
        int choice = -2; // -2 none
    };

    void Scan(GameContext& ctx);
    void AddVillage(GameContext& ctx, const StructureInfo& s);
    void EnsurePortrait(NpcRec& n);
    bool PrepareBuilding(GameContext& ctx, VillageRec& v, int b);
    Goal Decide(const GameContext& ctx, const NpcRec& n, int& param) const;
    Spot MakeSpot(GameContext& ctx, NpcRec& n, Goal g, int param);
    std::vector<Vec3> MakeRoute(GameContext& ctx, const VillageRec& v, const Vec3& from, int fromBuilding, const Spot& to) const;
    void Think(GameContext& ctx, int idx, bool force);
    void SpawnNpc(GameContext& ctx, int idx);
    void Despawn(GameContext& ctx, NpcRec& n);
    Villager* GetVillager(GameContext& ctx, NpcRec& n) const;
    void UpdatePresent(GameContext& ctx, float dt);
    void UpdateGossip(GameContext& ctx);
    void RunDemo(GameContext& ctx);
    void HandlePending(GameContext& ctx);
    void GiveGift(GameContext& ctx, int idx, int slot);
    void OpenTalk(GameContext& ctx, int idx, std::vector<std::string> pages, bool withChoices);
    std::vector<std::string> SmallTalk(GameContext& ctx, NpcRec& n);
    bool HeartSceneDue(const NpcRec& n, int& level) const;
    void PlayHeartScene(GameContext& ctx, int idx, int level, std::vector<std::string>& pages);
    void DeliverLetter(GameContext& ctx, NpcRec& n, const std::string& text, bool heart);
    NpcInfo MakeInfo(const NpcRec& n) const;
    int FindNpc(const std::string& key) const;
    float GroundAt(GameContext& ctx, float x, float y, float z) const;
    bool IsBirthday(const GameContext& ctx, const NpcRec& n) const;

    std::vector<std::unique_ptr<VillageRec>> m_villages;
    std::vector<std::unique_ptr<NpcRec>> m_npcs;
    std::vector<Letter> m_letters;
    uint32_t m_nextLetter = 1;
    ItemId m_letterItem = ITEM_NONE, m_heartLetterItem = ITEM_NONE;

    float m_scanTimer = 0.0f;
    float m_gossipTimer = 0.0f;
    int m_frame = 0;
    int m_thinkCursor = 0;
    int m_talkNpc = -1;
    Pending m_pending;
    int m_pendingGiftNpc = -1, m_pendingGiftSlot = -1;
    std::vector<NpcTalkOption> m_options;

    // debug hooks
    bool m_demo = false, m_demoDone = false, m_demoClose = false;
    std::string m_openScreen;
    bool m_openDone = false;
    int m_demoVillage = -1;
    std::vector<std::pair<int, int>> m_demoPoses; // npc, pose

    // VOXEL_STATS timing
    bool m_stats = false;
    int m_statFrames = 0;
    double m_updMs = 0.0;
    mutable double m_hudMs = 0.0;
};
} // namespace village
