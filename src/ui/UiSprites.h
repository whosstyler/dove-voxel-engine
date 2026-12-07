#pragma once
#include "ui/UiDraw.h"
#include "world/Dimension.h"

// ---------------------------------------------------------------------------------------------
// Small procedural pixel-art icons (16x16 UiImages, built once on first use) for the HUD, map and menus.
// ---------------------------------------------------------------------------------------------
enum class UiSprite : uint8_t
{
    HeartFull,
    HeartEmpty,
    Bolt,
    Coin,
    Sun,
    Moon,
    Cloud,
    Rain,
    Storm,
    Snow,
    Fog,
    Arrow,      // player marker, points up
    MarkHome,   // map markers (coloured disc + glyph)
    MarkVillage,
    MarkTemple,
    MarkTree,
    MarkCrystal,
    MarkTower,
    MarkStar,
    MarkDungeon,
    MarkRift,
    MarkCamp,
    Check,
    Museum,
    Count
};

// Never null.
const UiImage* UiSpriteImage(UiSprite s);
// Marker sprite for a structure type.
UiSprite UiMarkerFor(StructureType t);
