#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "game/GameSystem.h"
#include "game/LifeSimApi.h"
#include "game/quest/QuestGen.h"
#include "ui/QuestView.h"

class Screen;

// ---------------------------------------------------------------------------------------------
// Quests: the daily task board of every village (3 fresh notes a day, up to 5 side quests at once), villagers'
// personal requests (offered and handed in through the NPC talk options), and the Heartstone story (one chapter per
// monument and layer, ending with each layer's boss). Objectives are driven by GameEvents and a few polled states
// (where the player stands, what they carry, friendship). HUD: a compact tracker under the clock with a compass
// arrow to the target, and a fanfare banner with confetti when a quest is completed.
//
// Debug: VOXEL_QUEST_DEMO=1 starts a few quests with partial progress (story chapter 1 at its visit step, two board
// notes, a request); VOXEL_QUEST_DEMO=fanfare also completes one a moment later; VOXEL_QUEST_DEMO=letter starts the
// prologue at once (the mayor's letter on the board). VOXEL_OPEN_SCREEN=taskboard opens
// the nearest village's board. Key T cycles the tracked quest.
// ---------------------------------------------------------------------------------------------
struct BoardState
{
    uint32_t village = 0;
    std::string name;
    Region theme = Region::Plains;
    bool hasAnchor = false;
    int ax = 0, ay = 0, az = 0; // "taskboard" anchor
    int day = -1;
    std::vector<quest::Quest> tasks;
    uint8_t taken = 0; // bit per slot
    uint8_t done = 0;
};

class QuestSystem : public GameSystem, public IQuestLog, public INpcTalkProvider
{
public:
    static constexpr int MAX_SIDE = 5;

    const char* Name() const override { return "QuestSystem"; }
    void RegisterContent() override;
    void Init(GameContext& ctx) override;
    void OnNewGame(GameContext& ctx) override;
    void OnDimensionChanged(GameContext& ctx) override;
    void Update(GameContext& ctx, float dt) override;
    void OnEvent(GameContext& ctx, const GameEvent& e) override;
    bool OnUse(GameContext& ctx, UseAction& use) override;
    void CollectRender(const GameContext& ctx, RenderList& out) override;
    void DrawHud(const GameContext& ctx, UiDrawList& ui) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

    // IQuestLog
    void GetQuests(std::vector<QuestView>& out) const override;
    // INpcTalkProvider
    void GetTalkOptions(GameContext& ctx, const NpcInfo& npc, std::vector<NpcTalkOption>& out) override;
    bool GetTalkOverride(GameContext& ctx, const NpcInfo& npc, std::vector<std::string>& pages) override;

    // ---- task board API (QuestBoardScreen) ----
    enum class NoteState : uint8_t
    {
        Open,  // can be accepted
        Taken, // accepted, in progress
        Ready, // accepted, deliveries can be handed in
        Done
    };
    // Board of a village (0 = the nearest known village with a board), refreshed for today. Null if none.
    BoardState* BoardFor(GameContext& ctx, uint32_t village);
    NoteState StateOf(const GameContext& ctx, const BoardState& b, int slot) const;
    bool Accept(GameContext& ctx, BoardState& b, int slot);
    // Hands in a quest whose remaining objectives are deliveries (items are taken from the inventory).
    bool HandIn(GameContext& ctx, const std::string& questId);
    int SideCount() const;
    // Accepted board quests that can be handed in right now.
    std::vector<std::string> ReadyDeliveries(const GameContext& ctx) const;
    // The story waits for a talk with the mayor and no mayor NPC exists: the board shows the mayor's letter.
    bool StoryLetterWaiting() const;
    void ReadStoryLetter(GameContext& ctx);
    const quest::Quest* FindActive(const std::string& id) const;
    bool IsReady(const GameContext& ctx, const quest::Quest& q) const;

private:
    struct Fanfare
    {
        std::string title, reward;
        bool story = false;
    };
    struct Confetti
    {
        float x, y, vx, vy, spin, spinRate, size;
        uint32_t color;
        float life;
    };
    struct Request
    {
        int day = 0;
        uint8_t state = 0; // 0 offered, 1 accepted, 2 declined, 3 done
    };

    // progress
    void ApplyEvent(GameContext& ctx, const GameEvent& e);
    void Poll(GameContext& ctx);
    bool Bump(GameContext& ctx, quest::Quest& q, size_t i, int amount);
    void Check(GameContext& ctx, quest::Quest& q);
    void OnStageDone(GameContext& ctx, quest::Quest& q, const quest::Objective& o);
    void Complete(GameContext& ctx, quest::Quest& q);
    void GiveReward(GameContext& ctx, const quest::Reward& r);
    void Cleanup();
    template <class F> void ForEachActive(F&& f);

    // story
    void UpdateStory(GameContext& ctx, float dt);
    void StartChapter(GameContext& ctx, int chapter);
    void ResolveHint(GameContext& ctx);
    void StartSearch(StructureType type, int maxRing);
    void StepSearch(GameContext& ctx);
    void ApplyHint(GameContext& ctx, const StructureInfo* s);

    // world
    void ScanNearby(GameContext& ctx);
    void RefreshBoard(GameContext& ctx, BoardState& b, const StructureInfo* village);
    void RefreshNpcs(GameContext& ctx);
    INpcDirectory* Npcs(const GameContext& ctx) const;
    bool RequestFor(GameContext& ctx, const NpcInfo& npc, quest::Quest& out);
    void OpenBoard(GameContext& ctx, uint32_t village);

    // tracker
    const quest::Quest* Tracked() const;
    void CycleTracked();
    void DrawTracker(const GameContext& ctx, class UiPainter& p);
    void DrawFanfare(const GameContext& ctx, class UiPainter& p, float dt);
    void SpawnConfetti(GameContext& ctx);

    void DebugDemo(GameContext& ctx);

    // ---- state (saved) ----
    std::vector<quest::Quest> m_active; // board + npc quests
    std::vector<quest::Quest> m_completed;
    quest::Quest m_main;
    bool m_mainActive = false;
    int m_chapter = 0; // current (or next) chapter
    std::map<uint32_t, BoardState> m_boards;
    std::map<std::string, Request> m_requests; // npc key -> today's request state
    std::string m_tracked;

    // ---- runtime ----
    std::vector<StructureInfo> m_nearby;
    Vec3 m_scanPos{1e9f, 0, 1e9f};
    float m_scanTimer = 0.0f, m_pollTimer = 0.0f, m_npcTimer = 0.0f, m_fxTimer = 0.0f;
    float m_storyTimer = 6.0f; // seconds until the next chapter starts
    std::string m_hintKey;
    float m_hintRetry = 0.0f;
    Vec3 m_hintOrigin;
    struct Search
    {
        bool active = false, found = false;
        StructureType type = StructureType::Village;
        int cx = 0, cz = 0, ring = 0, idx = 0, maxRing = 0, wait = 0, cells = 0;
        float ox = 0, oz = 0, best = 1e18f;
        double ms = 0.0;
        StructureInfo result;
        std::string key; // m_hintKey it was started for
    } m_search;
    std::vector<StructureInfo> m_tmp;
    std::vector<NpcInfo> m_npcs; // cached directory (refreshed every second)
    std::vector<uint8_t> m_npcMark; // per m_npcs: 0 none, 1 request on offer, 2 ready to hand in
    Vec3 m_playerPos;
    float m_playerYaw = 0.0f;
    float m_time = 0.0f;
    int m_frame = 0;
    std::string m_demo;
    bool m_demoDone = false, m_fanfareDemoDone = false;

    // HUD
    std::vector<Fanfare> m_fanfares;
    float m_fanfareT = -1.0f;
    std::vector<Confetti> m_confetti;
    float m_pulse = 0.0f;
    int m_progressSig = -1;
    std::string m_progressId;
};

std::unique_ptr<Screen> MakeTaskBoardScreen(uint32_t village);
