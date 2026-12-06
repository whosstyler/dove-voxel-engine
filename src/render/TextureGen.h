#pragma once
#include <d3d11.h>

// Procedurally paints every block texture (pixel-art style, BLOCK_TEXTURE_SIZE^2, RGBA8 sRGB) into a
// Texture2DArray with one layer per TextureId (layer = enum value) and a full mip chain
// (alpha-preserving mips for cutout textures). Alpha < 0.5 = hole for cutout/plant textures.
// The returned SRV is bound by the Renderer at t0 for all terrain shaders.
constexpr int BLOCK_TEXTURE_SIZE = 32;

bool CreateBlockTextureArray(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11ShaderResourceView** outSrv);

// Average linear colour of a texture layer (for particles / debris tint). rgb in 0..1.
void GetTextureAverageColor(int textureLayer, float outRgb[3]);
