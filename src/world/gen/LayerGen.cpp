// Placeholder layer generators (replaced by the underworld work item): an enclosed stone cavern for the
// underground dimensions and a single floating island for the Sky.
#include "world/gen/LayerGen.h"

#include <cmath>

namespace
{
class PlaceholderLayer final : public ChunkGenerator
{
public:
    PlaceholderLayer(Dimension d, uint32_t seed) : m_dim(d), m_seed(seed) {}

    void Generate(Chunk& chunk) const override
    {
        chunk.blocks.fill(BlockId::Air);
        chunk.meta.fill(0);
        const bool sky = m_dim == Dimension::Sky;
        for (int z = 0; z < CHUNK_SIZE_Z; ++z)
            for (int x = 0; x < CHUNK_SIZE_X; ++x)
            {
                const int wx = chunk.WorldX() + x, wz = chunk.WorldZ() + z;
                if (sky)
                {
                    const float r = std::sqrt(static_cast<float>(wx * wx + wz * wz));
                    if (r > 24.0f) continue;
                    const int depth = static_cast<int>(12.0f * (1.0f - r / 24.0f)) + 1;
                    for (int y = 140 - depth; y <= 140; ++y)
                        chunk.Set(x, y, z, y == 140 ? BlockId::Grass : BlockId::Stone);
                    continue;
                }
                const int floor = 40 + static_cast<int>(6.0f * std::sin(wx * 0.07f) * std::cos(wz * 0.05f));
                const int ceil = 120 + static_cast<int>(10.0f * std::sin(wz * 0.04f + 1.0f));
                for (int y = 0; y < CHUNK_HEIGHT; ++y)
                {
                    if (y > floor && y < ceil) continue;
                    BlockId id = (y == 0 || y == CHUNK_HEIGHT - 1) ? BlockId::Bedrock : BlockId::Stone;
                    if (y == floor && m_dim == Dimension::Crystal && ((wx * 7 + wz * 13) % 23) == 0)
                        id = BlockId::Glowstone;
                    chunk.Set(x, y, z, id);
                }
            }
    }

    const char* BiomeName(int, int) const override { return DimensionName(m_dim); }

    Region GetRegion(int, int, int) const override
    {
        switch (m_dim)
        {
        case Dimension::Crystal: return Region::CrystalCaverns;
        case Dimension::LostJungle: return Region::LostJungle;
        case Dimension::Magma: return Region::MagmaDepths;
        case Dimension::Dream: return Region::DreamRealm;
        default: return Region::SkyIslands;
        }
    }

    Vec3 FindArrival(int x, int z, bool) const override
    {
        if (m_dim == Dimension::Sky) return Vec3(0.5f, 141.0f, 0.5f);
        const int floor = 40 + static_cast<int>(6.0f * std::sin(x * 0.07f) * std::cos(z * 0.05f));
        return Vec3(x + 0.5f, static_cast<float>(floor + 1), z + 0.5f);
    }

    int SeaLevel() const override { return -1; }

private:
    Dimension m_dim;
    uint32_t m_seed;
};
} // namespace

std::unique_ptr<ChunkGenerator> CreateLayerGenerator(Dimension d, uint32_t seed)
{
    return std::make_unique<PlaceholderLayer>(d, seed);
}
