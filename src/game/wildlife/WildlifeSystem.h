#pragma once
#include <cstdint>
#include <vector>

#include "game/GameState.h"
#include "game/GameState.h"
#include "game/GameSystem.h"
#include "game/wildlife/WildAnimal.h"

// Spawns, feeds and remembers the land / air wildlife (see WildAnimal.h). The aquatic life (fish, dolphins...)
// lives in wildlife/aquatic.
//
// Debug: VOXEL_SPAWN=deer,fox@sleep,bird.robin*3,... puts those species in an arc in front of the camera
// (tame and pinned in place) and turns the natural spawner off (VOXEL_SPAWN_KEEP=1 keeps it on).
// Suffixes: @sleep @alert @graze @stand @run @fly @hang.
class WildlifeSystem : public GameSystem
{
public:
    const char* Name() const override { return "wildlife"; }
    void RegisterContent() override;
    void Init(GameContext& ctx) override;
    void OnNewGame(GameContext& ctx) override;
    void OnDimensionChanged(GameContext& ctx) override;
    void Update(GameContext& ctx, float dt) override;
    bool OnUse(GameContext& ctx, UseAction& use) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

private:
    enum Place : uint8_t
    {
        PLACE_GROUND,
        PLACE_PERCH,   // birds: canopy top or ground
        PLACE_TRUNK,   // squirrel / koala
        PLACE_WATER,   // around water (frog, kingfisher, dragonfly)
        PLACE_AIR,     // butterflies, surface bats
        PLACE_CAVE     // bats (ceiling)
    };
    struct Rule
    {
        int species = 0;
        uint32_t regions = 0;
        float weight = 1.0f;
        float day = 1.0f, night = 1.0f; // time of day multipliers
        float rain = 1.0f;              // multiplier while raining
        uint8_t seasons = 15;           // SEASON_BIT_* mask
        int gmin = 1, gmax = 1;         // group size
        Place place = PLACE_GROUND;
        bool flock = false;             // also used for sky flocks
    };

    void BuildRules();
    void Census(GameContext& ctx);
    bool TrySpawn(GameContext& ctx, bool initial);
    wildlife::WildAnimal* SpawnOne(GameContext& ctx, const Rule& rule, const Vec3& around, int group, bool initial, Region region);
    void SpawnFlock(GameContext& ctx);
    void UpdateFlocks(GameContext& ctx, float dt);
    void DebugSpawn(GameContext& ctx);
    int PickVariant(const wildlife::SpeciesDef& d, Region region, Season season, uint32_t& rng) const;
    float Rnd() { m_rng = m_rng * 1664525u + 1013904223u; return static_cast<float>((m_rng >> 8) & 0xFFFFFF) / 16777216.0f; }

    std::vector<Rule> m_rules;
    std::vector<int> m_counts; // alive per species (census, bumped on spawn)
    int m_total = 0, m_birds = 0, m_bugs = 0;
    uint32_t m_rng = 0x9E3779B9u;
    float m_censusTimer = 0.0f;
    float m_spawnTimer = 0.0f;
    float m_fillTimer = 12.0f;  // initial fill window after a world load
    float m_flockTimer = 4.0f;
    int m_flockSeq = 0;
    int m_groupSeq = 0;
    int m_frames = 0;
    bool m_debugDone = false;
    bool m_debugOnly = false;
    uint32_t m_spawnSeq = 1;
};
