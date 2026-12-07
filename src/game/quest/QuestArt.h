#pragma once
#include <cstdint>

#include "game/quest/QuestTypes.h"
#include "ui/UiDraw.h"

// ---------------------------------------------------------------------------------------------
// Procedural art of the quest UI: ink-and-watercolour doodles for the task notes, the cork board, rubber stamps,
// the mayor's envelope, and the Heartstone item icons. Images are built once on first use and live forever.
// ---------------------------------------------------------------------------------------------
namespace quest
{
const UiImage* DoodleImage(Doodle d); // 32x32, transparent background
const UiImage* CorkImage();           // 96x96, tileable
enum class Stamp : uint8_t
{
    Taken,
    Done,
    New
};
const UiImage* StampImage(Stamp s); // 80x32, white-ish ink (tint it)
const UiImage* EnvelopeImage();     // 48x34

// ItemDef::paintIcon for the Heartstones (0 = shard, 1..6 = caves .. sky).
using IconPaintFn = void (*)(uint32_t* rgba, int size);
IconPaintFn HeartstoneIcon(int index);
// Glow colour of a Heartstone (0xRRGGBB).
uint32_t HeartstoneColor(int index);
} // namespace quest
