#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "ui/Screen.h"
#include "ui/UiDraw.h"

// ---------------------------------------------------------------------------------------------
// Village screens: the gift picker and the letter reader, plus the procedural letter item icons.
// ---------------------------------------------------------------------------------------------
namespace village
{
// Lists the inventory's giftable stacks; onPick(slot index) fires once when one is clicked (the screen then
// closes). Do not open screens from onPick: record the choice and act in the system's Update.
std::unique_ptr<Screen> MakeGiftScreen(const std::string& npcName, const UiImage* portrait, uint32_t portraitColor,
                                       std::function<void(int)> onPick);
// A letter on cream paper with a wax seal.
std::unique_ptr<Screen> MakeLetterScreen(const std::string& from, const std::string& text, bool heartfelt);

void PaintLetterIcon(uint32_t* rgba, int size);
void PaintHeartLetterIcon(uint32_t* rgba, int size);
} // namespace village
