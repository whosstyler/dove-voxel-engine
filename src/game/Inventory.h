#pragma once
#include <cstdint>

#include "game/Items.h"

class SaveWriter;
class SaveReader;

struct ItemStack
{
    ItemId id = ITEM_NONE;
    int count = 0;
    uint32_t data = 0; // per-stack extra (tool durability / watering-can water / quality); 0 by default

    bool Empty() const { return id == ITEM_NONE || count <= 0; }
};

// Player inventory: 36 slots, the first 9 are the hotbar.
class Inventory
{
public:
    static constexpr int SLOTS = 36;
    static constexpr int HOTBAR = 9;

    // Adds items, merging into existing stacks first (hotbar first), then empty slots.
    // Returns how many did NOT fit.
    int Add(ItemId id, int count, uint32_t data = 0);
    // Removes up to count items of id (any slots, last slots first). Returns how many were removed.
    int Remove(ItemId id, int count);
    int CountOf(ItemId id) const;
    bool Has(ItemId id, int count = 1) const { return CountOf(id) >= count; }
    // Free space for id (stack room + empty slots).
    int RoomFor(ItemId id) const;

    ItemStack& Slot(int i) { return m_slots[i]; }
    const ItemStack& Slot(int i) const { return m_slots[i]; }
    int SelectedIndex() const { return m_selected; }
    void Select(int hotbarIndex);
    ItemStack& Selected() { return m_slots[m_selected]; }
    const ItemStack& Selected() const { return m_slots[m_selected]; }
    // Removes n from the selected stack (consumables, placed blocks).
    void ConsumeSelected(int n = 1);
    void Clear();
    void Swap(int a, int b);

    void Save(SaveWriter& w) const;
    void Load(SaveReader& r);

private:
    ItemStack m_slots[SLOTS];
    int m_selected = 0;
};
