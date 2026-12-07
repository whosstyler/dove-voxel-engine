#include "world/WaterSim.h"

#include <algorithm>

namespace
{
constexpr int64_t COORD_OFFSET = int64_t(1) << 26;
constexpr int WAKE_FLOW_RADIUS = WaterRules::MAX_SLOPE_DISTANCE + 1;
} // namespace

int64_t WaterSim::Key(int x, int y, int z)
{
    return ((static_cast<int64_t>(x) + COORD_OFFSET) << 35) | ((static_cast<int64_t>(z) + COORD_OFFSET) << 8) |
           static_cast<int64_t>(y & 255);
}

void WaterSim::Decode(int64_t key, int& x, int& y, int& z)
{
    y = static_cast<int>(key & 255);
    z = static_cast<int>(((key >> 8) & ((int64_t(1) << 27) - 1)) - COORD_OFFSET);
    x = static_cast<int>((key >> 35) - COORD_OFFSET);
}

int WaterSim::View::SpreadMask(int x, int y, int z) const
{
    int64_t k = Key(x, y, z);
    auto it = maskCache.find(k);
    if (it != maskCache.end()) return it->second;
    int mask = WaterRules::ComputeSpreadMask(*this, x, y, z);
    maskCache.emplace(k, mask);
    return mask;
}

void WaterSim::Push(int x, int y, int z)
{
    if (y < 0 || y >= CHUNK_HEIGHT) return;
    int64_t k = Key(x, y, z);
    if (m_queued.insert(k).second) m_queue.push_back(k);
}

void WaterSim::Wake(int x, int y, int z) { Push(x, y, z); }

void WaterSim::WakeAround(const Host& host, int x, int y, int z)
{
    for (int dy = -1; dy <= 1; ++dy)
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) Push(x + dx, y + dy, z + dz);

    // A terrain change alters the flow preference (path to the nearest drop) of water on the same level
    // and one level above within the slope search distance.
    for (int dy = 0; dy <= 1; ++dy)
    {
        int yy = y + dy;
        if (yy < 0 || yy >= CHUNK_HEIGHT) continue;
        for (int dz = -WAKE_FLOW_RADIUS; dz <= WAKE_FLOW_RADIUS; ++dz)
            for (int dx = -WAKE_FLOW_RADIUS; dx <= WAKE_FLOW_RADIUS; ++dx)
                if (host.Cell(x + dx, yy, z + dz) >= 0) Push(x + dx, yy, z + dz);
    }
    m_maskCache.clear();
}

int WaterSim::Tick(Host& host, int maxUpdates)
{
    if (m_queue.empty()) return 0;

    std::vector<int64_t> work;
    work.swap(m_queue);
    m_queued.clear();
    m_maskCache.clear();

    struct Change
    {
        int x, y, z, state;
    };
    std::vector<Change> changes;
    View view{host, m_maskCache};

    size_t count = std::min(work.size(), static_cast<size_t>(std::max(maxUpdates, 1)));
    for (size_t i = 0; i < count; ++i)
    {
        int x, y, z;
        Decode(work[i], x, y, z);
        int c = host.Cell(x, y, z);
        if (c == WaterRules::SOLID || WaterRules::IsSourceCell(c)) continue;
        int ns = WaterRules::ComputeState(view, x, y, z);
        int cur = c >= 0 ? c : WaterRules::OPEN;
        if (ns != cur) changes.push_back({x, y, z, ns});
    }
    // Over budget: keep the remainder for the next tick.
    for (size_t i = count; i < work.size(); ++i)
        if (m_queued.insert(work[i]).second) m_queue.push_back(work[i]);

    for (const Change& ch : changes)
    {
        host.SetWaterCell(ch.x, ch.y, ch.z, ch.state);
        // Every cell whose ComputeState reads this one.
        Push(ch.x, ch.y - 1, ch.z);
        Push(ch.x, ch.y + 1, ch.z);
        for (int d = 0; d < 4; ++d)
        {
            Push(ch.x + WaterRules::DX[d], ch.y, ch.z + WaterRules::DZ[d]);
            Push(ch.x + WaterRules::DX[d], ch.y + 1, ch.z + WaterRules::DZ[d]);
        }
    }
    return static_cast<int>(changes.size());
}

void WaterSim::ForgetChunk(const ChunkCoord& c)
{
    if (m_queue.empty()) return;
    std::vector<int64_t> kept;
    kept.reserve(m_queue.size());
    for (int64_t k : m_queue)
    {
        int x, y, z;
        Decode(k, x, y, z);
        if (ChunkCoordFromBlock(x, z) == c)
            m_queued.erase(k);
        else
            kept.push_back(k);
    }
    m_queue.swap(kept);
}

void WaterSim::Clear()
{
    m_queue.clear();
    m_queued.clear();
    m_maskCache.clear();
}
