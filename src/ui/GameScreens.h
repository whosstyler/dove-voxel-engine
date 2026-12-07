#pragma once

struct GameContext;
class HudSystem;

// Registers the standard screens with ctx.ui: "inventory", "map", "quests", "collections", "pause".
void RegisterGameScreens(GameContext& ctx, HudSystem* hud);
