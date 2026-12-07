#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "game/GameSystem.h"
#include "game/Items.h"

namespace Shops
{
// A village museum building found through its "museum" anchor. The generator's frame (rotation) is not part of
// the anchor, so the layout orientation is recovered from the blocks around the door (see Resolve).
struct MuseumSite
{
    uint32_t villageId = 0;
    int ax = 0, ay = 0, az = 0;   // anchor cell (outside the door, standing height)
    int vcx = 0, vcz = 0;         // village centre (the door faces it)
    int state = 0;                // 0 unresolved, 1 resolved
    int fzx = 0, fzz = 1;         // unit vector from the door into the building
    int floorY = 0;               // standing height inside
    double retryAt = 0.0;         // next resolve attempt (ctx.time)
};

// In-world museum exhibits drawn as box models: fish tanks (donated fish swim), wall bug cases, relic / gem
// pedestals with spotlights. Only built for sites near the player.
class MuseumDisplays
{
public:
    // `donated` = donated item ids, newest first. Appends boxes and a few point lights to `out`.
    void Collect(const GameContext& ctx, std::vector<MuseumSite>& sites, const std::vector<ItemId>& donated, RenderList& out);

    struct Palette
    {
        uint32_t body = 0, belly = 0, accent = 0;
        float size = 1.0f;
        int variant = 0;
    };
    struct Voxel
    {
        float x, y, w, h; // in 1/8 units, x right, y up (0..8)
        uint32_t color;
    };

private:
    const Palette& PaletteOf(ItemId id);
    const std::vector<Voxel>& VoxelsOf(ItemId id);
    bool Resolve(const GameContext& ctx, MuseumSite& s) const;
    std::unordered_map<ItemId, Palette> m_pal;
    std::unordered_map<ItemId, std::vector<Voxel>> m_vox;
};
} // namespace Shops
