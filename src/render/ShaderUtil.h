#pragma once
#include <d3d11.h>
#include <d3dcommon.h>
#include <wrl/client.h>

#include <string>

using Microsoft::WRL::ComPtr;

// Resolves a shader file name (e.g. L"terrain.hlsl") to a full path. Searches VOXEL_SHADER_DIR
// (the source tree, so edits + F5 reload work live) first, then <exe dir>/shaders/.
std::wstring ResolveShaderPath(const wchar_t* fileName);

// Compiles one entry point from a file in the shader directory. #include resolves relative to the
// file. On failure logs the compiler output (file:line) and returns false. Targets: vs_5_0, ps_5_0, cs_5_0.
bool CompileShader(const wchar_t* fileName, const char* entry, const char* target, ID3DBlob** outBlob,
                   const D3D_SHADER_MACRO* defines = nullptr);

bool CreateVertexShader(ID3D11Device* device, const wchar_t* fileName, const char* entry, ID3D11VertexShader** out,
                        ID3DBlob** outBytecode = nullptr, const D3D_SHADER_MACRO* defines = nullptr);
bool CreatePixelShader(ID3D11Device* device, const wchar_t* fileName, const char* entry, ID3D11PixelShader** out,
                       const D3D_SHADER_MACRO* defines = nullptr);
bool CreateComputeShader(ID3D11Device* device, const wchar_t* fileName, const char* entry, ID3D11ComputeShader** out,
                         const D3D_SHADER_MACRO* defines = nullptr);
