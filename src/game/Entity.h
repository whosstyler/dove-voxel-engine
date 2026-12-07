#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/MathTypes.h"
#include "render/RenderBox.h"

struct GameContext;

enum class EntityKind : uint8_t
{
    Animal,
    Bug,
    Npc,
    Mob,
    Boss,
    Projectile,
    Prop,
    ItemDrop,
    Effect,
    Count
};
constexpr uint32_t KindBit(EntityKind k) { return 1u << static_cast<uint32_t>(k); }
constexpr uint32_t KIND_ALL = 0xFFFFFFFFu;
constexpr uint32_t KIND_HOSTILE = KindBit(EntityKind::Mob) | KindBit(EntityKind::Boss);
constexpr uint32_t KIND_CREATURE = KindBit(EntityKind::Animal) | KindBit(EntityKind::Bug) | KindBit(EntityKind::Npc) |
                                   KindBit(EntityKind::Mob) | KindBit(EntityKind::Boss);

struct DamageInfo
{
    float amount = 1.0f;
    Vec3 from;               // position of the attacker / impact source
    float knockback = 4.0f;  // impulse (blocks/s) away from `from`
    uint32_t sourceId = 0;   // attacking entity id (0 = player / world)
    bool fromPlayer = false;
    int element = 0;         // 0 physical, 1 fire, 2 frost, 3 crystal, 4 void (resistances / FX)
};

// Everything entities and systems draw this frame.
struct RenderList
{
    std::vector<RenderBox> boxes;
    std::vector<PointLight> lights;
    void Clear()
    {
        boxes.clear();
        lights.clear();
    }
};

// Base of every dynamic world object. Owned by EntityManager. Subclasses live with their system
// (wildlife, villagers, mobs, bosses, drops, props).
class Entity
{
public:
    virtual ~Entity() = default;

    uint32_t id = 0;               // assigned by EntityManager::Add (never 0)
    EntityKind kind = EntityKind::Prop;
    std::string species;           // "deer", "koi", "villager:mira", "slime" ...
    Vec3 pos;                      // feet / bottom centre
    Vec3 vel;
    float yaw = 0.0f;              // facing (0 = +Z)
    float radius = 0.4f;           // horizontal half extent (collision / picking)
    float height = 0.8f;
    float health = 10.0f, maxHealth = 10.0f;
    bool alive = true;             // false = removed at the end of the update
    bool persistent = false;       // keep updating / never despawn when far (NPCs, bosses, pets)
    bool sleeping = false;         // set by the manager: outside the active radius this frame (Update not called)
    bool highlighted = false;      // the player's interaction target this frame (draw with BOX_OUTLINE)
    float hitFlash = 0.0f;         // 0..1, decays; pass to PushBox flash
    float age = 0.0f;              // seconds since spawn (maintained by the manager)
    float despawnDistance = 160.0f; // non-persistent entities further than this from the player are removed

    virtual void Update(GameContext& ctx, float dt) = 0;
    virtual void Draw(const GameContext& ctx, RenderList& out) const = 0;
    // RMB on the entity. Return true if handled (stops the default use).
    virtual bool Interact(GameContext& ctx) { (void)ctx; return false; }
    // Default: lose health, flash, knock back, die at 0.
    virtual void OnHit(GameContext& ctx, const DamageInfo& dmg);
    virtual std::string DisplayName() const { return species; }
    // Centre of the bounding box.
    Vec3 Center() const { return pos + Vec3(0.0f, height * 0.5f, 0.0f); }
};

class EntityManager
{
public:
    static constexpr float ACTIVE_RADIUS = 96.0f; // entities further than this from the player sleep

    Entity* Add(std::unique_ptr<Entity> e);
    Entity* Get(uint32_t id) const;
    // Updates awake entities, ages them, decays hitFlash, despawns far non-persistent ones, removes dead ones.
    void Update(GameContext& ctx, const Vec3& playerPos, float dt);
    // Draws entities within maxDist that intersect the view cone (forward = unit view dir, cosHalfFov =
    // cos of the larger half-FOV, padded by the entity's size).
    void CollectRender(const GameContext& ctx, const Vec3& eye, const Vec3& forward, float cosHalfFov, float maxDist,
                       RenderList& out) const;
    // Closest entity (kind in mask) whose AABB the ray hits within maxDist; tOut = distance.
    Entity* Raycast(const Vec3& origin, const Vec3& dir, float maxDist, uint32_t kindMask = KIND_ALL,
                    float* tOut = nullptr) const;
    void Query(const Vec3& center, float radius, std::vector<Entity*>& out, uint32_t kindMask = KIND_ALL) const;
    int Count() const { return static_cast<int>(m_entities.size()); }
    int CountSpecies(const std::string& species) const;
    void ForEach(const std::function<void(Entity&)>& fn);
    // Removes everything (dimension change). Persistent entities too: their systems respawn them.
    void Clear();

private:
    std::vector<std::unique_ptr<Entity>> m_entities;
    uint32_t m_nextId = 1;
};
