#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/MathTypes.h"
#include "game/Items.h"

// ---------------------------------------------------------------------------------------------
// Gameplay events: systems post them (GameContext::Post) and every system receives them next frame in
// GameSystem::OnEvent (double-buffered, so posting while handling is safe). Quests, collections,
// friendship, achievements, audio stingers and toasts are all driven from here.
// ---------------------------------------------------------------------------------------------
enum class GameEventType : uint8_t
{
    ItemGained,      // item, count
    ItemUsed,        // item (tool swing / consumable eaten)
    ItemSold,        // item, count, id = coins earned
    ItemBought,      // item, count, id = coins spent
    ItemCrafted,     // item, count
    ItemCooked,      // item, count
    ItemDonated,     // item (museum)
    BlockBroken,     // id = BlockId, x y z
    BlockPlaced,     // id = BlockId, x y z
    CropPlanted,     // item = seed, x y z
    CropWatered,     // x y z
    CropHarvested,   // item = crop, count
    FishCaught,      // item, id = size in cm
    BugCaught,       // item
    ForageCollected, // item
    AnimalFed,       // tag = species, id = entity id
    AnimalBefriended,// tag = species, id = entity id
    NpcTalked,       // tag = npc key
    GiftGiven,       // tag = npc key, item, id = reaction (-1 dislike, 0 neutral, 1 like, 2 love)
    QuestAccepted,   // tag = quest key
    QuestCompleted,  // tag = quest key
    MobKilled,       // tag = species
    BossDefeated,    // tag = boss key
    LandmarkDiscovered, // id = structure id, tag = name
    DimensionEntered,// id = Dimension
    PlayerFainted,
    PlayerHurt,      // id = damage (rounded)
    DayStarted,      // id = total day count
    SeasonStarted,   // id = Season
    DialogueChoice,  // tag = npc key, id = choice index
    Custom           // tag = free-form "system:event" string
};

struct GameEvent
{
    GameEventType type = GameEventType::Custom;
    ItemId item = ITEM_NONE;
    int count = 1;
    int64_t id = 0;
    float x = 0, y = 0, z = 0;
    std::string tag;
};

class EventBus
{
public:
    void Post(const GameEvent& e) { m_pending.push_back(e); }
    // Swaps: returns the events posted since the last Flip (to deliver this frame).
    const std::vector<GameEvent>& Flip()
    {
        m_current.swap(m_pending);
        m_pending.clear();
        return m_current;
    }

private:
    std::vector<GameEvent> m_pending, m_current;
};
