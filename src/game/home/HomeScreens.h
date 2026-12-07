#pragma once
#include <memory>

class Screen;

// The home upgrade screen ("home_upgrade"): level progress, a painted sketch of the house, the next upgrade's
// cost (coins + materials, have / need) and the Build button.
std::unique_ptr<Screen> MakeHomeUpgradeScreen();
