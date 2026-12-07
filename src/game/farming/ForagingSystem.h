#pragma once
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "game/GameSystem.h"
#include "game/farming/CropModels.h"
#include "game/farming/FarmData.h"

// ---------------------------------------------------------------------------------------------
// Foraging: deterministic per-day forage spots (mushrooms, berries, herbs, flowers, shells, crystals...) around
// the player, chosen by biome / season / layer, plus wiggling "artifact spots" that give relics when dug with a
// shovel. Spots live on a 5-block cell grid; a cell's contents are a pure function of (seed, day, dimension, cell),
// so only the cells picked today are saved.
//
//   RMB / LMB on a forage spot          pick it up (ForageCollected event)
//   shovel on an artifact spot           dig up a relic (or clay / sticks / fibre)
//   VOXEL_FARM_DEMO=1|forage             debug: one of every forage item and three artifact spots in front of the camera
// ---------------------------------------------------------------------------------------------
class ForagingSystem : public GameSystem
{
public:
    const char* Name() const override { return "ForagingSystem"; }
    void RegisterContent() override;
    void Init(GameContext& ctx) override;
    void OnNewGame(GameContext& ctx) override;
    void OnDimensionChanged(GameContext& ctx) override;
    void Update(GameContext& ctx, float dt) override;
    void OnEvent(GameContext& ctx, const GameEvent& e) override;
    bool OnUse(GameContext& ctx, UseAction& use) override;
    void CollectRender(const GameContext& ctx, RenderList& out) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

private:
    struct Spot
    {
        uint64_t key = 0;
        Vec3 pos;           // on the ground (top of the ground block)
        int def = -1;       // index into ForageDefs(), -1 = artifact spot
        uint8_t hash = 0;
        float born = 0.0f;  // ctx.time it appeared (grow-in animation)
        bool demo = false;
        Region region = Region::Plains;
    };

    static uint64_t CellKey(Dimension d, int cx, int cy, int cz);
    static uint32_t Hash(uint32_t seed, int day, uint64_t key, uint32_t salt);
    static float H01(uint32_t h) { return static_cast<float>(h & 0xFFFFFF) / 16777216.0f; }

    void Scan(GameContext& ctx);
    // 0 = no spot here (decided), 1 = spot created, -1 = not decidable yet (chunk not loaded)
    int MakeSpot(GameContext& ctx, int cx, int cy, int cz, bool cave, uint64_t key);
    void Pick(GameContext& ctx, size_t idx);
    void Dig(GameContext& ctx, size_t idx);
    void UpdateTarget(GameContext& ctx);
    const Farm::CropModel& ModelFor(int def);
    float Rand01();
    void RunDemo(GameContext& ctx);

    std::vector<Spot> m_spots;
    struct CellInfo
    {
        int cx, cy, cz;
        bool has; // a spot was created here (else the terrain was unsuitable)
    };
    std::unordered_map<uint64_t, CellInfo> m_cells; // cells with a spot / rejected terrain (pure-hash misses are not stored)
    std::unordered_set<uint64_t> m_picked;      // cells picked / dug today
    std::unordered_set<int> m_found;            // relic item ids ever dug (for the rarity weighting)
    std::vector<Farm::CropModel> m_models;
    bool m_ground[256] = {}, m_diggable[256] = {};
    int m_day = -1;
    uint8_t m_seasonBit = 1;
    Vec3 m_lastScan;
    float m_scanTimer = 0.0f, m_sparkleTimer = 0.0f, m_hintCd = 0.0f;
    bool m_hasTarget = false;
    size_t m_target = 0;
    float m_digFx = 0.0f;
    int m_frame = 0, m_demoStage = 0;
    uint32_t m_rng = 0x13579BDu;
};
