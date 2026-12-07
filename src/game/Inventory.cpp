#include "game/Inventory.h"

#include <algorithm>
#include <utility>

#include "game/SaveFile.h"

int Inventory::Add(ItemId id, int count, uint32_t data)
{
    if (id == ITEM_NONE || count <= 0) return 0;
    const int maxStack = std::max(1, Items::Get(id).maxStack);
    for (auto& s : m_slots)
    {
        if (count == 0) break;
        if (s.id == id && s.count > 0 && s.count < maxStack && s.data == data)
        {
            int n = std::min(count, maxStack - s.count);
            s.count += n;
            count -= n;
        }
    }
    for (auto& s : m_slots)
    {
        if (count == 0) break;
        if (s.Empty())
        {
            int n = std::min(count, maxStack);
            s = ItemStack{id, n, data};
            count -= n;
        }
    }
    return count;
}

int Inventory::Remove(ItemId id, int count)
{
    int removed = 0;
    for (int i = SLOTS - 1; i >= 0 && removed < count; --i)
    {
        ItemStack& s = m_slots[i];
        if (s.id != id || s.count <= 0) continue;
        int n = std::min(count - removed, s.count);
        s.count -= n;
        removed += n;
        if (s.count <= 0) s = ItemStack{};
    }
    return removed;
}

int Inventory::CountOf(ItemId id) const
{
    int n = 0;
    for (const auto& s : m_slots)
        if (s.id == id) n += s.count;
    return n;
}

int Inventory::RoomFor(ItemId id) const
{
    const int maxStack = std::max(1, Items::Get(id).maxStack);
    int room = 0;
    for (const auto& s : m_slots)
    {
        if (s.Empty()) room += maxStack;
        else if (s.id == id) room += std::max(0, maxStack - s.count);
    }
    return room;
}

void Inventory::Select(int hotbarIndex) { m_selected = ((hotbarIndex % HOTBAR) + HOTBAR) % HOTBAR; }

void Inventory::ConsumeSelected(int n)
{
    ItemStack& s = m_slots[m_selected];
    s.count -= n;
    if (s.count <= 0) s = ItemStack{};
}

void Inventory::Clear()
{
    for (auto& s : m_slots) s = ItemStack{};
}

void Inventory::Swap(int a, int b)
{
    if (a < 0 || b < 0 || a >= SLOTS || b >= SLOTS) return;
    std::swap(m_slots[a], m_slots[b]);
}

void Inventory::Save(SaveWriter& w) const
{
    w.I32(m_selected);
    int used = 0;
    for (const auto& s : m_slots) used += s.Empty() ? 0 : 1;
    w.I32(used);
    for (int i = 0; i < SLOTS; ++i)
    {
        const ItemStack& s = m_slots[i];
        if (s.Empty()) continue;
        w.I32(i);
        w.Str(Items::Get(s.id).key);
        w.I32(s.count);
        w.U32(s.data);
    }
}

void Inventory::Load(SaveReader& r)
{
    Clear();
    m_selected = std::clamp(r.I32(), 0, HOTBAR - 1);
    int used = r.I32();
    for (int k = 0; k < used && r.Ok(); ++k)
    {
        int i = r.I32();
        std::string key = r.Str();
        int count = r.I32();
        uint32_t data = r.U32();
        ItemId id = Items::Find(key);
        if (i >= 0 && i < SLOTS && id != ITEM_NONE && count > 0) m_slots[i] = ItemStack{id, count, data};
    }
}
