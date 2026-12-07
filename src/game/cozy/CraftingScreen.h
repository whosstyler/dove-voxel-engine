#pragma once
#include <memory>
#include <string>

#include "ui/Screen.h"

struct ChestData;

// Self-contained screens of the crafting layer (drawn straight into the UiDrawList so they can be restyled
// or replaced by the UI toolkit without touching the systems).
std::unique_ptr<Screen> MakeCraftingScreen(const std::string& station);
// `chest` must outlive the screen (it lives in the CraftingSystem's map).
std::unique_ptr<Screen> MakeChestScreen(ChestData* chest);
