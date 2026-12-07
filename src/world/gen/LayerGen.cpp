// Entry point of the layer dimensions: one generator per Dimension (implementations in world/gen/layers/).
#include "world/gen/LayerGen.h"

#include "world/gen/layers/Layers.h"

std::unique_ptr<ChunkGenerator> CreateLayerGenerator(Dimension d, uint32_t seed)
{
    switch (d)
    {
    case Dimension::Crystal: return CreateCrystalLayer(seed);
    case Dimension::LostJungle: return CreateJungleLayer(seed);
    case Dimension::Magma: return CreateMagmaLayer(seed);
    case Dimension::Dream: return CreateDreamLayer(seed);
    case Dimension::Sky: return CreateSkyLayer(seed);
    default: return CreateCrystalLayer(seed);
    }
}
