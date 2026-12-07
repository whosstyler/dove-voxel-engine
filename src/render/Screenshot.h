#pragma once
#include <d3d11.h>

// Copies a (single-sample) RGBA8/BGRA8 texture, e.g. the swap chain back buffer, to a staging texture and
// writes it as a 24-bit PNG through WIC. The bytes are written as stored (sRGB-encoded for the back buffer).
bool SaveTextureToPng(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* texture, const wchar_t* path);
