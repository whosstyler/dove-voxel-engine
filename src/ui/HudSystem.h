#pragma once
#include <string>
#include <vector>

#include "game/GameSystem.h"
#include "ui/MapCache.h"
#include "ui/UiDraw.h"

class UiPainter;

// User settings changed from the pause menu (kept in saves/settings.cfg).
struct HudSettings
{
    float volume = 1.0f;   // master volume 0..1
    float music = 0.7f;    // music volume 0..1
    float sfx = 1.0f;      // effects + ambience volume 0..1
    float hudScale = 1.0f; // UI scale multiplier
};

// A structure the player has seen (name and place are remembered across saves for the map and the log).
struct KnownLandmark
{
    uint32_t id = 0;
    std::string name;
    StructureType type = StructureType::Village;
    int dim = 0;
    int x = 0, y = 0, z = 0;
};

// The always-on HUD (hotbar, health/energy, clock, minimap, region banner), the explored-map cache, and the
// registration of the standard screens: "inventory", "map", "quests", "collections", "pause".
// Debug hooks: VOXEL_OPEN_SCREEN=<screen name> opens a screen shortly after start, VOXEL_OPEN_TAB=<n> picks the
// collections tab / pause settings (1), VOXEL_UI_DEMO=1 adds demo items (sprite icons, collections).
class HudSystem : public GameSystem
{
public:
    const char* Name() const override { return "HudSystem"; }
    void RegisterContent() override;
    void Init(GameContext& ctx) override;
    void OnNewGame(GameContext& ctx) override;
    void OnDimensionChanged(GameContext& ctx) override;
    void Update(GameContext& ctx, float dt) override;
    void OnEvent(GameContext& ctx, const GameEvent& e) override;
    void DrawHud(const GameContext& ctx, UiDrawList& ui) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

    MapCache& Map() { return m_map; }
    const std::vector<KnownLandmark>& Landmarks() const { return m_landmarks; }
    // Looks for structures near (x, z) and remembers them (the map shows the discovered ones).
    void ScanStructures(GameContext& ctx, int x, int z, int radius);

    HudSettings settings;
    void ApplySettings(GameContext& ctx);
    void SaveSettings() const;
    int debugTab = 0;

private:
    void DrawMinimap(const GameContext& ctx, UiPainter& p);
    void DrawClock(const GameContext& ctx, UiPainter& p);
    void DrawHotbar(const GameContext& ctx, UiPainter& p);
    void DrawBars(const GameContext& ctx, UiPainter& p);
    void DrawRegionBanner(const GameContext& ctx, UiPainter& p);
    void UpdateMinimap(GameContext& ctx);
    void Remember(const StructureInfo& s, Dimension d);

    MapCache m_map;
    std::vector<KnownLandmark> m_landmarks;

    // minimap
    UiImage m_mini;
    int m_miniX = 1 << 30, m_miniZ = 1 << 30;
    uint32_t m_miniRevision = 0xFFFFFFFFu;
    int m_miniDim = -1, m_miniMode = -1;
    float m_scanTimer = 0.0f;

    // hotbar popup
    int m_lastSlot = -1;
    ItemId m_lastItem = ITEM_NONE;
    float m_popupTime = 99.0f;

    // region banner
    Region m_shownRegion = Region::Count;
    Dimension m_shownDim = Dimension::Count;
    Region m_candidate = Region::Count;
    Dimension m_candidateDim = Dimension::Count;
    float m_candidateTime = 0.0f;
    float m_bannerTime = 99.0f;
    std::string m_bannerText, m_bannerSub;

    int m_frame = 0;
    bool m_debugOpened = false;
};
