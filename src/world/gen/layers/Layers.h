#pragma once
#include <cstdint>
#include <memory>

#include "world/Dimension.h"

// One generator per layer dimension (see LayerGen.h for the single public entry point).
std::unique_ptr<ChunkGenerator> CreateCrystalLayer(uint32_t seed);
std::unique_ptr<ChunkGenerator> CreateJungleLayer(uint32_t seed);
std::unique_ptr<ChunkGenerator> CreateMagmaLayer(uint32_t seed);
std::unique_ptr<ChunkGenerator> CreateDreamLayer(uint32_t seed);
std::unique_ptr<ChunkGenerator> CreateSkyLayer(uint32_t seed);
