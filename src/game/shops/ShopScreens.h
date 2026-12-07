#pragma once
#include <memory>

#include "game/shops/ShopCommon.h"
#include "ui/Screen.h"

class ShopSystem;

// Buy / sell / upgrade screen of a village shop.
std::unique_ptr<Screen> MakeShopScreen(ShopSystem* sys, const Shops::Session& s);
// Museum donation + collection screen. tab: 0 donate, 1 fish, 2 bugs, 3 relics, 4 gems.
std::unique_ptr<Screen> MakeMuseumScreen(ShopSystem* sys, const Shops::Session& s, int tab);
