#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "game/GameSystem.h"
#include "game/farming/FarmData.h"

// ---------------------------------------------------------------------------------------------
// Farming: plant seeds / saplings on tilled soil, water them (CozyCore's watering can, rain), harvest ripe crops.
// Crops are plain data (position, type, watered-days age) rendered as animated box models; saplings grow into
// fruit trees. See FarmData.cpp for the crop table and CropModels.cpp for the models.
//
//   RMB with seeds on Farmland / WetFarmland   plant (saplings on grass / dirt)
//   RMB / LMB on a ripe crop                    harvest (pop, particles, CropHarvested event)
//   RMB / LMB on a withered crop                clear it
//   VOXEL_FARM_DEMO=1|home                      debug: tills and plants every crop at every stage (see RunDemo)
// ---------------------------------------------------------------------------------------------
class FarmingSystem : public GameSystem
{
public:
    const char* Name() const override { return "FarmingSystem"; }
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

    // For other systems / quests: crops planted in a dimension.
    int CropCount(Dimension d) const { return static_cast<int>(m_fields[static_cast<int>(d)].crops.size()); }

private:
    enum CropFlags : uint8_t
    {
        CF_WITHERED = 1,   // wrong season: cannot be harvested, clear it
        CF_REGROWING = 2,  // harvested at least once and growing its next crop
        CF_ALWAYS_RIPE = 4, // debug demo trees: show fruit in any season
        CF_STALE = 8        // the soil still reads wet from yesterday (Tools dries it a little later); not saved
    };
    struct Crop
    {
        int x = 0, y = 0, z = 0; // the soil block
        int16_t type = 0;        // index into Farm::Crops()
        int16_t age = 0;         // watered days
        int32_t wetDay = -1;     // last total day the soil was wet (trees: the day fruit is ripe again)
        uint8_t quality = 0;     // 1 = golden
        uint8_t flags = 0;
        uint8_t hash = 0;        // per-tile variation
        float pop = 0.0f;        // growth / harvest pop animation, 1 -> 0
    };
    struct Field
    {
        std::vector<Crop> crops;
        std::unordered_map<uint64_t, uint32_t> index;
    };
    struct Pop // a harvested item flying to the player
    {
        Vec3 pos, vel;
        float t = 0.0f;
        uint32_t color = 0xFFFFFFFFu;
        bool golden = false;
    };

    static uint64_t Key(int x, int y, int z);
    Field& Fld(Dimension d) { return m_fields[static_cast<int>(d)]; }
    Crop* Find(Dimension d, int x, int y, int z);
    Crop& AddCrop(Dimension d, int x, int y, int z, int type, int age, int wetDay, int quality, int flags);
    void RemoveCrop(Dimension d, uint64_t key);

    int StageOf(const Crop& c) const;
    bool Ripe(const Crop& c, uint8_t seasonBit) const;
    int AgeForStage(int type, int stage) const;

    void ScanCrops(GameContext& ctx);
    void UpdateTarget(GameContext& ctx);
    bool TryPlant(GameContext& ctx, UseAction& use, int cropIdx);
    void Harvest(GameContext& ctx, Crop& c);
    void ClearWithered(GameContext& ctx, Crop& c);
    void GrowDay(GameContext& ctx);
    void Sparkle(GameContext& ctx, const Crop& c, bool strong);
    void RunDemo(GameContext& ctx);
    float Rand01();

    Field m_fields[static_cast<int>(Dimension::Count)];
    std::vector<uint64_t> m_popping;
    std::vector<Pop> m_pops;
    bool m_plantable[256] = {};

    uint64_t m_target = 0;
    bool m_hasTarget = false;
    float m_targetDist = 0.0f;
    size_t m_scanCursor = 0;
    float m_plantCd = 0.0f, m_infoCd = 0.0f, m_witherToast = 0.0f;
    int m_rainDay = -9999;
    int m_warnedSeason = -1;
    int m_frame = 0;
    int m_demoStage = 0;
    uint32_t m_rng = 0x2468ACEu;
    uint8_t m_curSeasonBit = 1;
    int m_today = 0;
    void Sync(const GameContext& ctx);
};
