#pragma once
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

#include "game/GameSystem.h"

// ---------------------------------------------------------------------------------------------
// Landmarks: the structures the world generator places (villages, monuments, rifts...).
//  - Discovery: walking into a structure's bounds posts LandmarkDiscovered once per structure
//    (id = structure id, tag = name), with a toast and a chime. Saved in its own section.
//  - Lights: "light:<n>" / "lamp:<n>" anchors (param = 0xRRGGBB) near the player become point lights;
//    warm ones flicker like flames, village lamps only burn at night.
//  - Lore: RMB on a lore tablet opens a small screen with the monument's story (anchor "lore",
//    param = structure type * 10 + variant).
// The structure list is refreshed a couple of times per second, never per frame.
// ---------------------------------------------------------------------------------------------
class LandmarkSystem final : public GameSystem
{
public:
    const char* Name() const override { return "LandmarkSystem"; }
    void OnDimensionChanged(GameContext& ctx) override;
    void Update(GameContext& ctx, float dt) override;
    bool OnUse(GameContext& ctx, UseAction& use) override;
    void CollectRender(const GameContext& ctx, RenderList& out) override;
    void Save(SaveWriter& w) const override;
    void Load(SaveReader& r, GameContext& ctx) override;

    // For other systems (map markers, quests).
    bool IsDiscovered(uint32_t id) const { return m_discovered.count(id) != 0; }
    // Structures around the player (within ~SCAN_RADIUS), refreshed every SCAN_INTERVAL seconds.
    const std::vector<StructureInfo>& Nearby() const { return m_nearby; }
    // Lore text for a "lore" anchor param (never null).
    static const char* LoreText(int loreParam);

    static constexpr float SCAN_INTERVAL = 0.5f;
    static constexpr int SCAN_RADIUS = 128;
    static constexpr float LIGHT_RANGE = 64.0f;
    static constexpr int MAX_LIGHTS = 24;

private:
    struct LightSource
    {
        int x, y, z;
        float color[3]; // linear
        float radius;
        float flicker;
        bool lamp; // village lamp: night only
        float dist2;
    };

    void Scan(GameContext& ctx);

    std::vector<StructureInfo> m_nearby;
    std::vector<LightSource> m_lights;      // every light anchor of m_nearby
    std::vector<LightSource*> m_lightOrder; // scratch for picking the nearest (no per-frame allocation)
    std::unordered_set<uint32_t> m_discovered;
    float m_scanTimer = 0.0f;
    Dimension m_dimension = Dimension::Surface;
};
