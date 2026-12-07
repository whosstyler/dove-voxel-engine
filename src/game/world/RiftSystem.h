#pragma once
#include <cstdint>
#include <vector>

#include "game/GameSystem.h"

// Travel between the layers of the world, made visible and safe:
//   - draws every Rift structure near the player: the glowing hole down ("rift" anchor: orbiting shards, a
//     swirling portal surface, lights, motes sucked into the dark) and the ascend beam back up ("ascend"
//     anchor: a tall shimmering light column with rising sparkles);
//   - standing in an ascend beam for ASCEND_TIME seconds travels to DimensionAbove (falling through a rift
//     hole is handled by Game::CheckRifts);
//   - lights the landmark "light:<n>" anchors of the underground / floating layers;
//   - shows a layer title banner on arrival;
//   - keeps the player safe in the strange layers: the Dream void wakes you on an island, falling off a sky
//     island drops you back to the Surface, standing on lava burns and bounces you off.
class RiftSystem final : public GameSystem
{
public:
    static constexpr float ASCEND_TIME = 1.5f;

    const char* Name() const override { return "RiftSystem"; }
    void OnDimensionChanged(GameContext& ctx) override;
    void Update(GameContext& ctx, float dt) override;
    void CollectRender(const GameContext& ctx, RenderList& out) override;
    void DrawHud(const GameContext& ctx, UiDrawList& ui) override;

private:
    struct Portal
    {
        Vec3 pos;           // feet-level centre of the hole rim / the beam base
        bool ascend = false;
        Dimension target = Dimension::Surface;
        float phase = 0.0f; // per-portal animation offset
    };
    struct AnchorLight
    {
        Vec3 pos;
        uint32_t rgb = 0xFFFFFF; // 0xRRGGBB
    };

    void Rescan(const GameContext& ctx);
    void UpdateHazards(GameContext& ctx, float dt);
    void SpawnPortalFx(GameContext& ctx);
    float Rand01();

    std::vector<StructureInfo> m_found; // reused scan buffer
    std::vector<Portal> m_portals;
    std::vector<AnchorLight> m_lights;
    Vec3 m_scanCenter;
    float m_scanTimer = 0.0f;
    bool m_scanned = false;

    float m_ascend = 0.0f;   // seconds spent in a beam (drains when outside)
    bool m_armed = true;     // the player has stood outside every beam since arriving (or loading)
    float m_fxTimer = 0.0f;
    float m_lavaTimer = 0.0f;
    float m_rescueCooldown = 0.0f;
    uint32_t m_rng = 0x9E3779B9u;

    // arrival banner
    int m_bannerDim = -1; // dimension the banner last announced (-1: none yet)
    float m_bannerAge = 1e9f;
    float m_bannerWait = 0.0f; // seconds the banner has waited for the new layer to stream in
};
