#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "game/GameSystem.h"
#include "game/cozy/HeldItem.h"

// ---------------------------------------------------------------------------------------------
// Tools: hold-to-mine with tool/tier rules, drops, tree felling, the hoe (farmland) and the watering can, the
// first-person held item and the starter kit. Runs last (SYS_ORDER_TOOLS) so other systems get the first
// chance at every use; what is left is handled here before Game's default break/place fallback.
// ---------------------------------------------------------------------------------------------
class ToolsSystem : public GameSystem
{
public:
    const char* Name() const override { return "ToolsSystem"; }
    void RegisterContent() override;
    void Init(GameContext& ctx) override;
    void OnNewGame(GameContext& ctx) override;
    void OnDimensionChanged(GameContext& ctx) override;
    void Update(GameContext& ctx, float dt) override;
    bool OnUse(GameContext& ctx, UseAction& use) override;
    void OnEvent(GameContext& ctx, const GameEvent& e) override;
    void CollectRender(const GameContext& ctx, RenderList& out) override;
    void DrawHud(const GameContext& ctx, UiDrawList& ui) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

    // Breaks one block as if mined with the held tool (drops, particles, sound, event). Other systems may use it.
    void BreakBlock(GameContext& ctx, int x, int y, int z, bool effects = true);
    // Plays a held-item swing animation only (no mining impact). For other systems' tools (rod, net, shovel).
    void PlaySwing(Cozy::SwingKind kind, float duration)
    {
        StartSwing(kind, duration);
        m_impactDone = true;
    }

private:
    struct Cell
    {
        int x, y, z;
    };
    struct FarmCell
    {
        int x, y, z;
        int wetDay; // calendar TotalDays() it was watered, -1 = dry
    };
    struct FellJob
    {
        std::vector<Cell> cells; // in breaking order
        size_t next = 0;
        float elapsed = 0.0f, delay = 0.03f;
        int logs = 0;
    };
    struct Tally
    {
        ItemId item;
        int count;
    };

    bool Primary(GameContext& ctx, UseAction& use);
    bool Secondary(GameContext& ctx, UseAction& use);
    bool TryFell(GameContext& ctx, int x, int y, int z);
    bool TryTill(GameContext& ctx, UseAction& use);
    bool TryWater(GameContext& ctx, UseAction& use);
    void StartSwing(Cozy::SwingKind kind, float duration);
    void AddTally(ItemId item, int count);
    void SpendEnergy(GameContext& ctx, float amount);
    std::vector<FarmCell>& Farm(Dimension d) { return m_farm[static_cast<int>(d)]; }
    void TrackFarm(Dimension d, int x, int y, int z, int wetDay);
    void UpdateFarm(GameContext& ctx);
    void RunDemo(GameContext& ctx);
    float Rand01();

    // mining state
    bool m_mining = false, m_miningFrame = false;
    int m_mx = 0, m_my = 0, m_mz = 0, m_normal[3] = {0, 1, 0};
    float m_progress = 0.0f;
    BlockId m_mBlock = BlockId::Air;
    float m_hitColor[4] = {0.5f, 0.5f, 0.5f, 1.0f};
    float m_gateToast = 0.0f, m_tiredToast = 0.0f;

    // swing / held item animation
    Cozy::HeldPose m_pose;
    float m_swingDuration = 0.4f;
    bool m_impactDone = true;
    ItemId m_lastHeld = ITEM_NONE;
    float m_swayX = 0.0f, m_swayY = 0.0f;
    float m_useTimer = 0.0f;
    float m_time = 0.0f;

    FellJob m_job;
    bool m_jobActive = false;
    std::vector<Tally> m_tally;
    float m_tallyTimer = 0.0f;
    bool m_tillable[256] = {};

    std::unordered_map<int, std::vector<FarmCell>> m_farm;
    size_t m_farmCursor = 0;
    int m_dryDay = -1; // farmland watered before this day dries out

    uint32_t m_rng = 0x9E3779B9u;
    int m_frame = 0;
    int m_demoStage = 0;
};
