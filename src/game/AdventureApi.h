#pragma once
#include <cstdint>
#include <string>

#include "core/MathTypes.h"

struct GameContext;
class Entity;

// ---------------------------------------------------------------------------------------------
// Contracts between the adventure systems (P4). Find them by name:
//   ctx.game->FindSystem("CombatSystem")  -> dynamic_cast<ICombat*>
//   ctx.game->FindSystem("DungeonSystem") -> dynamic_cast<IDungeon*>
// Both may be absent (null): always fall back gracefully.
//
// Item key namespaces: CombatSystem: armor.*, charm.*, ammo.*, loot.* (mob drops)
//                      DungeonSystem: key.*, trophy.*, relic_gear.* (boss drops), dungeon.*
// Weapons (weapon.sword.*, weapon.bow.*) are registered by CozyCore; CombatSystem gives them behaviour and may
// register extra weapon.* keys (check Items::Find first).
// Boss tags (GameEvent BossDefeated tag + "flag.boss.<x>" in Collections::discovered):
//   "boss.caves", "boss.crystal", "boss.jungle", "boss.magma", "boss.dream", "boss.sky"
// ---------------------------------------------------------------------------------------------

class ICombat
{
public:
    virtual ~ICombat() = default;
    // Spawns a hostile mob by species ("slime", "cave_bat", ...). `level` scales health/damage (1 = surface night).
    // Returns null for an unknown species.
    virtual Entity* SpawnMob(GameContext& ctx, const std::string& species, const Vec3& feet, float level) = 0;
    // Hit sparks + sound + optional shake at a world position (colour 0xRRGGBB, strength ~0..1).
    virtual void ImpactFx(GameContext& ctx, const Vec3& pos, uint32_t color, float strength) = 0;
    // Damage the player deals with the currently held weapon (base, before crits).
    virtual float PlayerAttackDamage(const GameContext& ctx) const = 0;
    // Fraction of incoming damage removed by worn armour (0..0.8).
    virtual float PlayerDefense(const GameContext& ctx) const = 0;
};

class IDungeon
{
public:
    virtual ~IDungeon() = default;
    // True inside the bounds of a dungeon (combat suppresses ambient mob spawning there).
    virtual bool InDungeon(const Vec3& p) const = 0;
    // True while a boss fight is running (music / HUD / no sleeping).
    virtual bool InBossFight() const = 0;
};
