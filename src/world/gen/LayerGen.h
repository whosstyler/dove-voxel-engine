#pragma once
#include <memory>

#include "world/Dimension.h"

// Generators for every non-Surface dimension (Crystal, LostJungle, Magma, Dream, Sky).
// Owned by the underworld work item; this is the only entry point the rest of the engine uses.
std::unique_ptr<ChunkGenerator> CreateLayerGenerator(Dimension d, uint32_t seed);
