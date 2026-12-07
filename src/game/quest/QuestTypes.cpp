#include "game/quest/QuestTypes.h"

#include <algorithm>
#include <cstdlib>

#include "game/SaveFile.h"

namespace quest
{
std::string Reward::Describe() const
{
    std::string s;
    auto add = [&](const std::string& part) {
        if (!s.empty()) s += ", ";
        s += part;
    };
    if (coins > 0) add(std::to_string(coins) + " coins");
    for (const auto& [key, count] : items)
    {
        const ItemId id = Items::Find(key);
        if (id == ITEM_NONE) continue;
        add(Items::Get(id).name + (count > 1 ? " x" + std::to_string(count) : std::string()));
    }
    if (friendship > 0 && !npc.empty()) add("friendship");
    if (!recipe.empty()) add("a new recipe");
    if (!lore.empty()) add("a journal page");
    return s;
}

bool Quest::HasHandIn() const
{
    for (const Objective& o : objs)
        if (o.IsHandIn()) return true;
    return false;
}

bool Quest::ObjectivesDone() const
{
    if (sequential) return stage >= static_cast<int>(objs.size());
    for (const Objective& o : objs)
        if (!o.Done()) return false;
    return true;
}

const Objective* Quest::Focus() const
{
    if (objs.empty()) return nullptr;
    if (sequential) return stage < static_cast<int>(objs.size()) ? &objs[static_cast<size_t>(stage)] : nullptr;
    for (const Objective& o : objs)
        if (!o.Done()) return &o;
    return &objs.back();
}

bool MatchItem(const std::string& f, ItemId id)
{
    if (f.empty()) return true;
    if (id == ITEM_NONE) return false;
    const ItemDef& d = Items::Get(id);
    if (f.rfind("cat:", 0) == 0) return static_cast<int>(d.category) == std::atoi(f.c_str() + 4);
    if (f.back() == '*') return d.key.compare(0, f.size() - 1, f, 0, f.size() - 1) == 0;
    return d.key == f;
}

bool MatchTag(const std::string& f, const std::string& tag)
{
    if (f.empty()) return true;
    if (f.back() == '*') return tag.compare(0, f.size() - 1, f, 0, f.size() - 1) == 0;
    return tag == f;
}

bool MatchBlock(const std::string& f, BlockId b)
{
    using B = BlockId;
    if (f.empty()) return b != B::Air;
    if (f.rfind("block:", 0) == 0) return static_cast<int>(b) == std::atoi(f.c_str() + 6);
    if (f == "ore")
        return b == B::CoalOre || b == B::IronOre || b == B::CopperOre || b == B::GoldOre || b == B::CrystalOre ||
               b == B::MoonstoneOre || b == B::JadeOre || b == B::MagmiteOre || b == B::StarlightOre || b == B::SkyglassOre;
    if (f == "log")
        return b == B::OakLog || b == B::BirchLog || b == B::SpruceLog || b == B::CherryLog || b == B::AcaciaLog ||
               b == B::JungleLog || b == B::PalmLog || b == B::MoonwoodLog || b == B::FallenLogX || b == B::FallenLogZ;
    if (f == "stone")
        return b == B::Stone || b == B::Cobblestone || b == B::Sandstone || b == B::Shale || b == B::Basalt ||
               b == B::Blackstone || b == B::MossyStone || b == B::Calcite || b == B::DreamStone;
    if (f == "crystal")
        return b == B::CrystalCyan || b == B::CrystalViolet || b == B::CrystalPink || b == B::CrystalShard || b == B::Amethyst;
    return false;
}

// ---- save ----
void WriteQuest(SaveWriter& w, const Quest& q)
{
    w.Str(q.id), w.Str(q.title), w.Str(q.desc), w.Str(q.giver), w.Str(q.giverKey);
    w.U8(static_cast<uint8_t>(q.source)), w.U8(static_cast<uint8_t>(q.doodle));
    w.Bool(q.sequential), w.I32(q.stage), w.Bool(q.needsReturn), w.U32(q.village), w.I32(q.day), w.I32(q.chapter);
    w.Bool(q.done), w.I32(q.dayDone);
    w.I32(static_cast<int32_t>(q.objs.size()));
    for (const Objective& o : q.objs)
    {
        w.U8(static_cast<uint8_t>(o.kind)), w.Str(o.key), w.Str(o.label), w.I32(o.target), w.I32(o.progress), w.Str(o.seen);
        w.Bool(o.hasLoc), w.U8(o.locDim), w.F32(o.lx), w.F32(o.ly), w.F32(o.lz), w.Str(o.locName);
    }
    const Reward& r = q.reward;
    w.I32(r.coins);
    w.I32(static_cast<int32_t>(r.items.size()));
    for (const auto& [k, n] : r.items) w.Str(k), w.I32(n);
    w.Str(r.npc), w.I32(r.friendship), w.Str(r.recipe), w.Str(r.flag), w.Str(r.lore);
}

bool ReadQuest(SaveReader& r, Quest& q)
{
    q = Quest{};
    q.id = r.Str(), q.title = r.Str(), q.desc = r.Str(), q.giver = r.Str(), q.giverKey = r.Str();
    q.source = static_cast<Source>(std::min<uint8_t>(r.U8(), 2));
    q.doodle = static_cast<Doodle>(std::min<uint8_t>(r.U8(), static_cast<uint8_t>(Doodle::Count) - 1));
    q.sequential = r.Bool(), q.stage = r.I32(), q.needsReturn = r.Bool(), q.village = r.U32(), q.day = r.I32();
    q.chapter = r.I32();
    q.done = r.Bool(), q.dayDone = r.I32();
    const int n = r.I32();
    for (int i = 0; i < n && i < 64 && r.Ok(); ++i)
    {
        Objective o;
        o.kind = static_cast<Obj>(std::min<uint8_t>(r.U8(), static_cast<uint8_t>(Obj::Count) - 1));
        o.key = r.Str(), o.label = r.Str(), o.target = r.I32(), o.progress = r.I32(), o.seen = r.Str();
        o.hasLoc = r.Bool(), o.locDim = r.U8(), o.lx = r.F32(), o.ly = r.F32(), o.lz = r.F32(), o.locName = r.Str();
        q.objs.push_back(std::move(o));
    }
    Reward& rw = q.reward;
    rw.coins = r.I32();
    const int ni = r.I32();
    for (int i = 0; i < ni && i < 64 && r.Ok(); ++i)
    {
        std::string k = r.Str();
        const int c = r.I32();
        rw.items.emplace_back(std::move(k), c);
    }
    rw.npc = r.Str(), rw.friendship = r.I32(), rw.recipe = r.Str(), rw.flag = r.Str(), rw.lore = r.Str();
    return r.Ok() && !q.id.empty();
}

uint64_t HashMix(uint64_t a, uint64_t b)
{
    uint64_t z = a * 0x9E3779B97F4A7C15ull ^ (b + 0x632BE59BD9B4E019ull + (a << 6) + (a >> 2));
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

uint64_t HashStr(const std::string& s)
{
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}
} // namespace quest
