#pragma once
#include <memory>
#include <string>

class CombatSystem;
class Screen;

// Gear screen (G, or "Ask about armour" at the blacksmith): the worn outfit and two charm slots (click to take
// off), combat stats, the gear in the bag (click to wear) and, at the blacksmith (forge = true), a Forge tab that
// makes armor.* / charm.* recipes from the bag for a small smithing fee. `smith` is the smith's name for the title.
std::unique_ptr<Screen> MakeGearScreen(CombatSystem& sys, bool forge, const std::string& smith);
