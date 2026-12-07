// Villages and the player's home: themed houses with interiors, shops, a museum, a plaza with a well and a task
// board, paths, lamps, benches, gardens, a farm plot and trees, all emitted as build ops (see SurfaceStructures.h).
#include "world/gen/surface/SurfaceStructures.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "world/Noise.h"

namespace surface
{
namespace
{
struct Theme
{
    BlockId wall, corner, beam, floor, foundation, roof, roofAlt, eave, path, plaza, plazaAccent, lamp;
    uint32_t lampColor;
    Biome treeBiome;
    bool flatRoof;
    bool fenceRing;
};

Theme GetTheme(VillageTheme t)
{
    using B = BlockId;
    switch (t)
    {
    case VillageTheme::Cherry:
        return {B::Plaster, B::CherryLog, B::DarkPlanks, B::CherryPlanks, B::StoneBricks, B::RoofPink, B::RoofPink,
                B::DarkPlanks, B::Gravel, B::StoneBricks, B::MossyStone, B::PaperLantern, 0xFF9A78u, Biome::CherryGrove, false,
                true};
    case VillageTheme::Snow:
        return {B::DarkPlanks, B::SpruceLog, B::SpruceLog, B::Planks, B::Cobblestone, B::Snow, B::RoofBlue, B::DarkPlanks,
                B::Gravel, B::StoneBricks, B::Cobblestone, B::Lantern, 0xFFB066u, Biome::Taiga, false, true};
    case VillageTheme::Beach:
        return {B::Plaster, B::PalmLog, B::Planks, B::Planks, B::SandstoneBricks, B::Thatch, B::RoofBlue, B::Thatch, B::Planks,
                B::SandstoneBricks, B::ChiseledSandstone, B::Lantern, 0xFFC890u, Biome::Beach, false, false};
    case VillageTheme::Desert:
        return {B::Sandstone, B::SandstoneBricks, B::ChiseledSandstone, B::Planks, B::SandstoneBricks, B::SandstoneBricks,
                B::SandstoneBricks, B::SandstoneBricks, B::Sandstone, B::SandstoneBricks, B::ChiseledSandstone, B::Lantern,
                0xFFB060u, Biome::Desert, true, false};
    case VillageTheme::Jungle:
        return {B::Planks, B::JungleLog, B::JungleLog, B::Planks, B::MossyStone, B::Thatch, B::Thatch, B::Thatch, B::DirtPath,
                B::MossyStone, B::Cobblestone, B::PaperLantern, 0xFFB070u, Biome::Jungle, false, false};
    default:
        return {B::Plaster, B::OakLog, B::OakLog, B::Planks, B::Cobblestone, B::RoofRed, B::RoofBlue, B::RoofRed, B::DirtPath,
                B::Cobblestone, B::StoneBricks, B::Lantern, 0xFFC27Au, Biome::Plains, false, true};
    }
}

enum BuildingKind
{
    BK_HOME,
    BK_GENERAL,
    BK_BLACKSMITH,
    BK_TAILOR,
    BK_FISHMONGER,
    BK_CAFE,
    BK_MUSEUM
};

struct Counters
{
    int lamps = 0;
    int benches = 0;
    int homes = 0;
};

void Lamp(Blueprint& bp, Counters& n, const Theme& th, int x, int y, int z, bool post)
{
    if (post) bp.Box(x, y, z, x, y + 1, z, BlockId::Fence);
    const int ly = post ? y + 2 : y;
    bp.Set(x, ly, z, th.lamp);
    bp.Anchor("lamp:" + std::to_string(n.lamps++), x, ly, z, static_cast<int>(th.lampColor));
}

// A themed building in frame f (w x d, door in the middle of the front wall). Emits its anchors.
void BuildBuilding(Blueprint& bp, const Frame& f, int w, int d, BuildingKind kind, Theme th, Counters& n, Rng& rng,
                   const char* homeAnchor = nullptr, const char* bedAnchor = nullptr)
{
    const int H = kind == BK_MUSEUM ? 5 : 4;
    if (kind == BK_BLACKSMITH)
    {
        th.wall = BlockId::StoneBricks;
        th.corner = BlockId::Cobblestone;
        th.beam = BlockId::DarkPlanks;
    }
    else if (kind == BK_MUSEUM)
    {
        th.wall = BlockId::Marble;
        th.corner = BlockId::MarblePillar;
        th.beam = BlockId::StoneBricks;
        th.floor = BlockId::StoneBricks;
        if (!th.flatRoof) th.roof = th.eave = BlockId::RoofBlue;
    }
    else if (kind == BK_HOME && th.roofAlt != th.roof && rng.Chance(0.35f))
        th.roof = th.eave = th.roofAlt;
    const BlockId roof = th.roof;

    // Clear the volume (grass, flowers) and lay the foundation and floor.
    f.Box(bp, -1, 1, -1, w, H + d / 2 + 4, d, BlockId::Air);
    f.Box(bp, 0, -2, 0, w - 1, 0, d - 1, th.foundation);
    f.Box(bp, 1, 0, 1, w - 2, 0, d - 2, th.floor);
    // Walls, timber corners, top beam, interior.
    f.Box(bp, 0, 1, 0, w - 1, H, d - 1, th.wall);
    f.Box(bp, 1, 1, 1, w - 2, H, d - 2, BlockId::Air);
    for (int c = 0; c < 4; ++c) f.Box(bp, (c & 1) ? w - 1 : 0, 1, (c & 2) ? d - 1 : 0, (c & 1) ? w - 1 : 0, H, (c & 2) ? d - 1 : 0, th.corner);
    f.Box(bp, 0, H, 0, w - 1, H, 0, th.beam);
    f.Box(bp, 0, H, d - 1, w - 1, H, d - 1, th.beam);
    f.Box(bp, 0, H, 0, 0, H, d - 1, th.beam);
    f.Box(bp, w - 1, H, 0, w - 1, H, d - 1, th.beam);
    // Windows: front/back pairs and one per side.
    const int wy0 = 2, wy1 = H == 5 ? 3 : 2;
    for (int lx : {2, w - 3})
    {
        if (lx == w / 2 || lx <= 0 || lx >= w - 1) continue;
        f.Box(bp, lx, wy0, 0, lx, wy1, 0, BlockId::Glass);
        f.Box(bp, lx, wy0, d - 1, lx, wy1, d - 1, BlockId::Glass);
    }
    f.Box(bp, 0, wy0, d / 2, 0, wy1, d / 2, BlockId::Glass);
    f.Box(bp, w - 1, wy0, d / 2, w - 1, wy1, d / 2, BlockId::Glass);
    // Door (open doorway) and doorstep.
    f.Box(bp, w / 2, 1, 0, w / 2, 2, 0, BlockId::Air);
    f.Set(bp, w / 2, 0, -1, th.path);

    // Roof: stepped gable with the ridge along local x, or a flat roof with a parapet.
    if (th.flatRoof)
    {
        f.Box(bp, -1, H + 1, -1, w, H + 1, d, roof);
        f.Box(bp, 0, H + 2, 0, w - 1, H + 2, d - 1, th.beam);
        f.Box(bp, 1, H + 2, 1, w - 2, H + 2, d - 2, BlockId::Air);
        for (int lx = 1; lx < w - 1; lx += 2) f.Set(bp, lx, H + 2, 0, BlockId::Air); // crenellations
    }
    else
    {
        for (int k = 0;; ++k)
        {
            const int zf = -1 + k, zb = d - k, ly = H + k;
            if (zf > zb) break;
            const BlockId mat = k == 0 ? th.eave : roof;
            f.Box(bp, -1, ly, zf, w, ly, zf, mat);
            f.Box(bp, -1, ly, zb, w, ly, zb, mat);
            if (k >= 1 && zf + 1 <= zb - 1)
            {
                f.Box(bp, 0, ly, zf + 1, 0, ly, zb - 1, th.wall);
                f.Box(bp, w - 1, ly, zf + 1, w - 1, ly, zb - 1, th.wall);
                if (k == 2 && d >= 7) // round gable window
                {
                    f.Set(bp, 0, ly, d / 2, BlockId::Glass);
                    f.Set(bp, w - 1, ly, d / 2, BlockId::Glass);
                }
            }
            if (zf >= zb - 1) break;
        }
    }

    // Door lantern outside, ceiling lantern inside.
    {
        int x, z;
        f.W(w / 2 + 1, -1, x, z);
        Lamp(bp, n, th, x, f.oy + 3, z, false);
        f.W(w / 2, d / 2, x, z);
        bp.Set(x, f.oy + H, z, BlockId::Lantern);
        bp.Anchor("lamp:" + std::to_string(n.lamps++), x, f.oy + H, z, 0xFFC27A);
    }

    auto anchorDoor = [&](const std::string& name) { f.Anchor(bp, name, w / 2, 1, -1); };
    switch (kind)
    {
    case BK_HOME:
    {
        f.Set(bp, 1, 1, d - 2, BlockId::Bed);
        f.Box(bp, w - 2, 1, d - 2, w - 2, 2, d - 2, BlockId::Bookshelf);
        f.Set(bp, w - 2, 1, d / 2, BlockId::Table);
        f.Set(bp, w - 3, 1, d / 2, BlockId::Bench);
        f.Set(bp, 1, 1, 1, BlockId::Barrel);
        if (rng.Chance(0.5f)) f.Set(bp, 2, 1, d - 2, BlockId::Bookshelf);
        if (homeAnchor) anchorDoor(homeAnchor);
        if (bedAnchor) f.Anchor(bp, bedAnchor, 1, 2, d - 2);
        break;
    }
    case BK_GENERAL:
        for (int lx = 2; lx <= w - 2; ++lx) f.Set(bp, lx, 1, d - 3, lx % 2 ? BlockId::Barrel : BlockId::Table);
        f.Box(bp, 1, 1, d - 2, w - 2, 2, d - 2, BlockId::Bookshelf);
        f.Set(bp, 1, 1, 1, BlockId::HayBale);
        f.Set(bp, w - 2, 1, 1, BlockId::Barrel);
        f.Box(bp, w / 2 - 1, H - 1, -1, w / 2 + 1, H - 1, -1, BlockId::Awning);
        anchorDoor("shop:general");
        break;
    case BK_BLACKSMITH:
        f.Box(bp, w - 3, 1, d - 3, w - 2, 2, d - 2, BlockId::Bricks); // forge
        f.Set(bp, w - 3, 1, d - 3, BlockId::Glowstone);
        f.Box(bp, w - 2, H + 1, d - 2, w - 2, H + d / 2 + 3, d - 2, BlockId::Bricks); // chimney
        f.Set(bp, 2, 1, d - 3, BlockId::StoneBricks);                                     // anvil block
        f.Set(bp, 1, 1, 1, BlockId::Barrel);
        f.Set(bp, 1, 1, d - 2, BlockId::Barrel);
        anchorDoor("shop:blacksmith");
        break;
    case BK_TAILOR:
        f.Box(bp, 1, 1, d - 2, w - 2, 2, d - 2, BlockId::Bookshelf);
        f.Set(bp, 2, 1, d / 2, BlockId::Table);
        f.Set(bp, w - 3, 1, d / 2, BlockId::Table);
        f.Set(bp, 1, 1, 1, BlockId::HayBale);
        f.Box(bp, -1, H - 1, -1, w, H - 1, -1, BlockId::Awning);
        anchorDoor("shop:tailor");
        break;
    case BK_FISHMONGER:
        for (int lx = 2; lx <= w - 3; ++lx) f.Set(bp, lx, 1, d - 3, BlockId::PackedIce); // fish on ice
        f.Box(bp, 1, 1, d - 2, w - 2, 1, d - 2, BlockId::Barrel);
        f.Set(bp, 1, 1, 1, BlockId::Barrel);
        f.Set(bp, w - 2, 1, 1, BlockId::Barrel);
        f.Box(bp, w / 2 - 1, H - 1, -1, w / 2 + 1, H - 1, -1, BlockId::Awning);
        anchorDoor("shop:fishmonger");
        break;
    case BK_CAFE:
        f.Set(bp, 2, 1, 2, BlockId::Table);
        f.Set(bp, 2, 1, 3, BlockId::Bench);
        f.Set(bp, w - 3, 1, 2, BlockId::Table);
        f.Set(bp, w - 3, 1, 3, BlockId::Bench);
        f.Box(bp, 1, 1, d - 2, w - 2, 1, d - 2, BlockId::Barrel);
        // Terrace with an awning in front.
        f.Box(bp, -1, H - 1, -2, w, H - 1, -1, BlockId::Awning);
        f.Set(bp, 1, 1, -2, BlockId::Table);
        f.Set(bp, 0, 1, -2, BlockId::Bench);
        f.Set(bp, w - 2, 1, -2, BlockId::Table);
        f.Set(bp, w - 1, 1, -2, BlockId::Bench);
        anchorDoor("shop:cafe");
        break;
    case BK_MUSEUM:
    {
        // Portico with marble pillars, display pedestals inside.
        f.Box(bp, -1, 0, -3, w, 0, -1, BlockId::Marble);
        for (int lx : {0, 2, w - 3, w - 1}) f.Box(bp, lx, 1, -3, lx, H, -3, BlockId::MarblePillar);
        f.Box(bp, -1, H + 1, -4, w, H + 1, -1, BlockId::StoneBricks);
        static const BlockId shows[6] = {BlockId::SpireCrystal, BlockId::GoldOre, BlockId::CoralPink, BlockId::AncientBricks,
                                         BlockId::CopperOre, BlockId::RuneStone};
        int s = 0;
        for (int lz = 3; lz <= d - 3; lz += 3)
            for (int lx : {2, w - 3})
            {
                f.Set(bp, lx, 1, lz, BlockId::Marble);
                f.Set(bp, lx, 2, lz, shows[s++ % 6]);
            }
        f.Box(bp, 1, 1, d - 2, w - 2, 3, d - 2, BlockId::Bookshelf);
        f.Box(bp, w / 2 - 1, 1, d - 2, w / 2 + 1, 3, d - 2, BlockId::Marble);
        f.Set(bp, w / 2, 2, d - 3, BlockId::LoreTablet);
        anchorDoor("museum");
        break;
    }
    }
}

struct Rect
{
    int x0, z0, x1, z1;
    bool Overlaps(const Rect& o, int gap) const
    {
        return x0 - gap <= o.x1 && x1 + gap >= o.x0 && z0 - gap <= o.z1 && z1 + gap >= o.z0;
    }
};
} // namespace

VillageTheme ThemeForSite(const Site& s)
{
    switch (s.biome)
    {
    case Biome::CherryGrove: return VillageTheme::Cherry;
    case Biome::SnowyTaiga:
    case Biome::SnowyPlains:
    case Biome::Taiga:
    case Biome::SnowyPeaks: return VillageTheme::Snow;
    case Biome::Desert:
    case Biome::Savanna: return VillageTheme::Desert;
    case Biome::Jungle:
    case Biome::BambooJungle: return VillageTheme::Jungle;
    case Biome::Beach: return VillageTheme::Beach;
    case Biome::Plains:
    case Biome::FlowerMeadow:
    case Biome::Forest:
    case Biome::BirchForest:
        // Cherry groves are small and rarely flat enough for a village: some temperate villages take the cherry style
        // (the theme plants its own cherry trees and blossom ground).
        if (s.coastal) return VillageTheme::Beach;
        return HashInts(0xC4E7u, s.cx, s.cz) % 3u == 0u ? VillageTheme::Cherry : VillageTheme::Meadow;
    default: return s.coastal ? VillageTheme::Beach : VillageTheme::Meadow;
    }
}

void PlanVillage(StructurePlan& plan, const Site& site, VillageTheme theme, int half, uint32_t seed)
{
    Blueprint bp(plan);
    const Theme th = GetTheme(theme);
    Rng rng(seed);
    Counters n;
    const int cx = site.cx, cz = site.cz, Y = site.y;
    plan.info.type = StructureType::Village;
    plan.info.x = cx, plan.info.y = Y + 1, plan.info.z = cz;
    // The theme region follows the village style (the site biome may be a neighbouring one at a biome edge).
    plan.info.theme = BiomeToRegion(site.biome);
    switch (theme)
    {
    case VillageTheme::Meadow: plan.info.theme = Region::Meadow; break;
    case VillageTheme::Cherry: plan.info.theme = Region::CherryGrove; break;
    case VillageTheme::Snow:
        if (plan.info.theme != Region::Taiga && plan.info.theme != Region::SnowyPeaks) plan.info.theme = Region::Snow;
        break;
    case VillageTheme::Beach: plan.info.theme = Region::Beach; break;
    case VillageTheme::Desert:
        if (plan.info.theme != Region::Savanna) plan.info.theme = Region::Desert;
        break;
    case VillageTheme::Jungle:
        if (plan.info.theme != Region::BambooJungle) plan.info.theme = Region::Jungle;
        break;
    }

    Terraform t;
    t.kind = Terraform::Flat;
    t.minX = cx - half, t.maxX = cx + half, t.minZ = cz - half, t.maxZ = cz + half;
    t.y = Y;
    t.landBiome = (theme == VillageTheme::Beach || theme == VillageTheme::Desert) ? Biome::Beach : site.biome;
    if (theme == VillageTheme::Meadow) t.groundBiome = Biome::Plains;
    else if (theme == VillageTheme::Cherry) t.groundBiome = Biome::CherryGrove;
    plan.terraform.push_back(t);

    // ---- Plaza: paved disc with an accent ring, a well in the middle ----
    bp.ClearPlants(cx - 11, Y + 1, cz - 11, cx + 11, Y + 1, cz + 11);
    bp.Disc(cx, cz, Y, Y, 10.5f, th.plazaAccent);
    bp.Disc(cx, cz, Y, Y, 9.2f, th.plaza, th.plazaAccent, 40);
    bp.Disc(cx, cz, Y, Y, 3.5f, th.plazaAccent);
    bp.Anchor("plaza", cx, Y + 1, cz - 4);
    // Well: stone ring around a water shaft, fence posts and a little roof.
    bp.Box(cx - 1, Y - 4, cz - 1, cx + 1, Y + 1, cz + 1, BlockId::StoneBricks);
    bp.Box(cx, Y - 3, cz, cx, Y, cz, BlockId::Water);
    bp.Set(cx, Y + 1, cz, BlockId::Air);
    for (int c = 0; c < 4; ++c) bp.Box(cx + ((c & 1) ? 1 : -1), Y + 2, cz + ((c & 2) ? 1 : -1), cx + ((c & 1) ? 1 : -1), Y + 3,
                                       cz + ((c & 2) ? 1 : -1), BlockId::Fence);
    bp.Box(cx - 2, Y + 4, cz - 2, cx + 2, Y + 4, cz + 2, th.flatRoof ? th.roof : th.eave);
    bp.Box(cx - 1, Y + 5, cz - 1, cx + 1, Y + 5, cz + 1, th.roof);
    bp.Set(cx, Y + 3, cz, BlockId::Lantern);
    bp.Anchor("lamp:" + std::to_string(n.lamps++), cx, Y + 3, cz, static_cast<int>(th.lampColor));
    bp.Anchor("well", cx, Y + 1, cz);
    // Task board, benches, plaza lamps, flower planters.
    bp.Set(cx + 5, Y + 1, cz, BlockId::TaskBoard);
    bp.Anchor("taskboard", cx + 5, Y + 1, cz);
    const int benchPos[4][2] = {{-5, -3}, {-5, 3}, {3, 5}, {-3, -5}};
    for (const auto& b : benchPos)
    {
        bp.Set(cx + b[0], Y + 1, cz + b[1], BlockId::Bench);
        bp.Anchor("bench:" + std::to_string(n.benches++), cx + b[0], Y + 1, cz + b[1]);
    }
    for (int c = 0; c < 4; ++c) Lamp(bp, n, th, cx + ((c & 1) ? 7 : -7), Y + 1, cz + ((c & 2) ? 7 : -7), true);
    static const BlockId flowers[5] = {BlockId::FlowerRed, BlockId::FlowerYellow, BlockId::Tulip, BlockId::Cornflower,
                                       BlockId::Daisy};
    for (int i = 0; i < 24; ++i)
    {
        const float a = static_cast<float>(i) * (2.0f * PI / 24.0f);
        const int fx = cx + static_cast<int>(std::lround(std::cos(a) * 10.0f)), fz = cz + static_cast<int>(std::lround(std::sin(a) * 10.0f));
        if (i % 6 == 0) continue; // gaps for paths
        bp.Set(fx, Y, fz, theme == VillageTheme::Desert || theme == VillageTheme::Beach ? BlockId::Sand : BlockId::Grass);
        if (theme != VillageTheme::Desert && theme != VillageTheme::Snow) bp.Soft(fx, Y + 1, fz, fx, Y + 1, fz, flowers[rng.Range(0, 4)]);
    }

    // ---- Lots: shops + museum on an inner ring, homes and the farm on an outer ring ----
    struct Lot
    {
        int cx, cz, w, d, rot;
        BuildingKind kind;
        bool farm;
        Rect r;
    };
    std::vector<Lot> lots;
    std::vector<Rect> taken;
    taken.push_back({cx - 11, cz - 11, cx + 11, cz + 11});
    auto tryPlace = [&](float angle, float radius, int w, int d, BuildingKind kind, bool farm) {
        for (int attempt = 0; attempt < 5; ++attempt)
        {
            const float rr = radius + static_cast<float>(attempt) * 3.0f;
            const int px = cx + static_cast<int>(std::lround(std::cos(angle) * rr));
            const int pz = cz + static_cast<int>(std::lround(std::sin(angle) * rr));
            const int rot = RotFacing(cx - px, cz - pz);
            const Frame f = Frame::Centered(px, Y, pz, w, d, rot);
            Rect r;
            f.Bounds(-1, -3, w, d, r.x0, r.z0, r.x1, r.z1);
            if (r.x0 < cx - half + 1 || r.x1 > cx + half - 1 || r.z0 < cz - half + 1 || r.z1 > cz + half - 1) return false;
            bool hit = false;
            for (const Rect& o : taken) hit |= r.Overlaps(o, 2);
            if (hit) continue;
            taken.push_back(r);
            lots.push_back({px, pz, w, d, rot, kind, farm, r});
            return true;
        }
        return false;
    };
    const float a0 = rng.Float() * 2.0f * PI;
    const BuildingKind shops[6] = {BK_MUSEUM, BK_GENERAL, BK_BLACKSMITH, BK_CAFE, BK_TAILOR, BK_FISHMONGER};
    for (int i = 0; i < 6; ++i)
    {
        const bool museum = shops[i] == BK_MUSEUM;
        tryPlace(a0 + static_cast<float>(i) * (2.0f * PI / 6.0f), museum ? 24.0f : 21.0f, museum ? 13 : 9, museum ? 11 : 8,
                 shops[i], false);
    }
    const int homes = rng.Range(7, 9);
    const int farmSlot = rng.Range(0, homes);
    for (int i = 0; i <= homes; ++i)
    {
        const float a = a0 + (static_cast<float>(i) + 0.5f) * (2.0f * PI / static_cast<float>(homes + 1));
        const float r = 36.0f + rng.Float() * 2.0f;
        if (i == farmSlot)
            tryPlace(a, r, 11, 9, BK_HOME, true);
        else
            tryPlace(a, r, rng.Chance(0.5f) ? 7 : 9, rng.Chance(0.5f) ? 6 : 7, BK_HOME, false);
    }

    // ---- Paths from every door (or farm gate) to the plaza; lamps along them ----
    for (const Lot& lot : lots)
    {
        const Frame f = Frame::Centered(lot.cx, Y, lot.cz, lot.w, lot.d, lot.rot);
        int sx, sz;
        f.W(lot.w / 2, -1, sx, sz);
        const float dx = static_cast<float>(cx - sx), dz = static_cast<float>(cz - sz);
        const float len = std::sqrt(dx * dx + dz * dz);
        const float ux = dx / len, uz = dz / len;
        const int px = std::abs(ux) > std::abs(uz) ? 0 : 1, pz = 1 - px; // perpendicular for 2-wide paths
        int steps = 0, lastX = INT32_MIN, lastZ = INT32_MIN;
        for (float s = 0.0f; s < len - 9.0f; s += 0.5f)
        {
            const int x = sx + static_cast<int>(std::lround(ux * s)), z = sz + static_cast<int>(std::lround(uz * s));
            if (x == lastX && z == lastZ) continue;
            lastX = x, lastZ = z;
            bp.Box(x, Y, z, x + px, Y, z + pz, th.path);
            bp.ClearPlants(x, Y + 1, z, x + px, Y + 1, z + pz);
            if (++steps % 11 == 6)
            {
                const int side = (steps / 11) % 2 ? 2 : -1;
                const int lx = x + pz * side, lz = z + px * side;
                const Rect lr{lx, lz, lx, lz};
                bool hit = false;
                for (const Rect& o : taken) hit |= lr.Overlaps(o, 1);
                if (!hit) Lamp(bp, n, th, lx, Y + 1, lz, true);
            }
        }
    }

    // ---- Trees between the lots ----
    for (int i = 0, placed = 0; i < 40 && placed < 9; ++i)
    {
        const float a = rng.Float() * 2.0f * PI, r = 14.0f + rng.Float() * static_cast<float>(half - 18);
        const int x = cx + static_cast<int>(std::cos(a) * r), z = cz + static_cast<int>(std::sin(a) * r);
        const Rect tr{x - 3, z - 3, x + 3, z + 3};
        bool hit = false;
        for (const Rect& o : taken) hit |= tr.Overlaps(o, 1);
        if (hit) continue;
        bp.Tree(x, Y + 1, z, th.treeBiome, HashInts(seed, i, 0x7EE));
        taken.push_back({x - 1, z - 1, x + 1, z + 1});
        ++placed;
    }

    // ---- Buildings, gardens, the farm ----
    for (const Lot& lot : lots)
    {
        const Frame f = Frame::Centered(lot.cx, Y, lot.cz, lot.w, lot.d, lot.rot);
        if (lot.farm)
        {
            // Fenced field of loose soil with an irrigation channel, a gate at the front and hay by the fence.
            f.Box(bp, -1, 1, -1, lot.w, 3, lot.d, BlockId::Air);
            f.Box(bp, 0, 0, 0, lot.w - 1, 0, lot.d - 1, BlockId::Dirt);
            f.Box(bp, 1, 0, lot.d / 2, lot.w - 2, 0, lot.d / 2, BlockId::Water);
            f.Box(bp, -1, 1, -1, lot.w, 1, -1, BlockId::Fence);
            f.Box(bp, -1, 1, lot.d, lot.w, 1, lot.d, BlockId::Fence);
            f.Box(bp, -1, 1, -1, -1, 1, lot.d, BlockId::Fence);
            f.Box(bp, lot.w, 1, -1, lot.w, 1, lot.d, BlockId::Fence);
            f.Set(bp, lot.w / 2, 1, -1, BlockId::Air);
            f.Set(bp, lot.w / 2 + 1, 1, -1, BlockId::Air);
            f.Set(bp, lot.w + 1, 1, 0, BlockId::HayBale);
            f.Set(bp, lot.w + 1, 1, 1, BlockId::Barrel);
            f.Anchor(bp, "farm", lot.w / 2, 1, lot.d / 2 - 1);
            continue;
        }
        if (lot.kind == BK_HOME)
        {
            const std::string id = std::to_string(n.homes++);
            const std::string ha = "home:" + id, ba = "bed:" + id;
            BuildBuilding(bp, f, lot.w, lot.d, BK_HOME, th, n, rng, ha.c_str(), ba.c_str());
            // Garden bed along one side.
            const int side = rng.Chance(0.5f) ? -2 : lot.w + 1;
            for (int lz = 0; lz < lot.d; ++lz)
            {
                if (theme == VillageTheme::Desert) break;
                f.Set(bp, side, 0, lz, theme == VillageTheme::Snow ? BlockId::SnowyGrass : BlockId::Grass);
                if (theme != VillageTheme::Snow) f.Box(bp, side, 1, lz, side, 1, lz, flowers[rng.Range(0, 4)]);
            }
        }
        else
            BuildBuilding(bp, f, lot.w, lot.d, lot.kind, th, n, rng);
    }

    // ---- A low fence around the village with openings on the four sides ----
    if (th.fenceRing)
    {
        const int e = half - 1;
        for (int s = 0; s < 4; ++s)
            for (int k = -e; k <= e; ++k)
            {
                if (std::abs(k) <= 3) continue;
                const int x = s < 2 ? cx + k : cx + (s == 2 ? -e : e), z = s < 2 ? cz + (s == 0 ? -e : e) : cz + k;
                bp.Set(x, Y + 1, z, BlockId::Fence);
            }
    }
}

void PlanPlayerHome(StructurePlan& plan, const Site& site, int faceDx, int faceDz, uint32_t seed)
{
    Blueprint bp(plan);
    Rng rng(seed);
    const Theme th = GetTheme(VillageTheme::Meadow);
    Counters n;
    const int Y = site.y;
    plan.info.type = StructureType::PlayerHome;
    plan.info.x = site.cx, plan.info.y = Y + 1, plan.info.z = site.cz;
    plan.info.theme = Region::Meadow; // the cottage is always built in the meadow style
    Terraform t;
    t.minX = site.cx - 12, t.maxX = site.cx + 12, t.minZ = site.cz - 12, t.maxZ = site.cz + 12;
    t.y = Y;
    t.landBiome = Biome::Plains;
    t.groundBiome = Biome::Plains;
    plan.terraform.push_back(t);

    // Lot frame: house at local x 0..6, farm at local x 10..18, both 7 deep (z 1..7), front facing the village.
    const int rot = RotFacing(faceDx, faceDz);
    const Frame lot = Frame::Centered(site.cx, Y, site.cz, 19, 9, rot);
    lot.Box(bp, -2, 0, -2, 20, 0, 10, BlockId::Grass);
    lot.Box(bp, -2, 1, -2, 20, 1, 10, BlockId::Air);
    int hx, hz;
    lot.W(3, 4, hx, hz);
    const Frame house = Frame::Centered(hx, Y, hz, 7, 7, rot);
    Theme cozy = th;
    cozy.roof = cozy.eave = BlockId::RoofRed;
    BuildBuilding(bp, house, 7, 7, BK_HOME, cozy, n, rng, "door", "bed");
    house.Box(bp, 3, 1, 1, 4, 1, 1, BlockId::Air); // keep the entrance clear of furniture
    house.Set(bp, 2, 1, 5, BlockId::Barrel);
    // Mailbox by the doorstep and a short path.
    house.Set(bp, 5, 1, -1, BlockId::Mailbox);
    house.Anchor(bp, "mailbox", 5, 1, -1);
    house.Box(bp, 3, 0, -3, 3, 0, -1, BlockId::DirtPath);
    int ix0, iz0, ix1, iz1;
    house.Bounds(1, 1, 5, 5, ix0, iz0, ix1, iz1);
    bp.Anchor("interior_min", ix0, Y + 1, iz0);
    bp.Anchor("interior_max", ix1, Y + 4, iz1);

    // Farm plot: loose soil inside a fence, a water source in the middle for the watering can.
    int fx0, fz0, fx1, fz1;
    lot.Bounds(10, 1, 18, 7, fx0, fz0, fx1, fz1);
    bp.Box(fx0, Y, fz0, fx1, Y, fz1, BlockId::Dirt);
    bp.Box(fx0, Y + 1, fz0, fx1, Y + 3, fz1, BlockId::Air);
    bp.Box(fx0 - 1, Y + 1, fz0 - 1, fx1 + 1, Y + 1, fz0 - 1, BlockId::Fence);
    bp.Box(fx0 - 1, Y + 1, fz1 + 1, fx1 + 1, Y + 1, fz1 + 1, BlockId::Fence);
    bp.Box(fx0 - 1, Y + 1, fz0 - 1, fx0 - 1, Y + 1, fz1 + 1, BlockId::Fence);
    bp.Box(fx1 + 1, Y + 1, fz0 - 1, fx1 + 1, Y + 1, fz1 + 1, BlockId::Fence);
    lot.Set(bp, 14, 1, 0, BlockId::Air); // gate
    int wx, wz;
    lot.W(14, 4, wx, wz);
    bp.Set(wx, Y, wz, BlockId::Water);
    bp.Anchor("farm_min", fx0, Y, fz0);
    bp.Anchor("farm_max", fx1, Y, fz1);
    lot.Set(bp, 9, 1, 8, BlockId::HayBale);
    // A tree and some flowers for coziness.
    int tx, tz;
    lot.W(-1, 8, tx, tz);
    bp.Tree(tx, Y + 1, tz, Biome::Plains, seed ^ 0x77);
    static const BlockId flowers[4] = {BlockId::Tulip, BlockId::Daisy, BlockId::Cornflower, BlockId::FlowerYellow};
    for (int i = 0; i < 6; ++i) lot.Set(bp, i, 1, -2, flowers[rng.Range(0, 3)]);
}
} // namespace surface
