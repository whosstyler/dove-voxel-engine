#include "render/ShaderUtil.h"

#include <d3dcompiler.h>
#include <windows.h>

#include <filesystem>

#include "core/Log.h"

namespace fs = std::filesystem;

std::wstring ResolveShaderPath(const wchar_t* fileName)
{
#ifdef VOXEL_SHADER_DIR
    {
        fs::path p = fs::path(VOXEL_SHADER_DIR) / fileName;
        std::error_code ec;
        if (fs::exists(p, ec)) return p.wstring();
    }
#endif
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    fs::path p = fs::path(exe).parent_path() / L"shaders" / fileName;
    std::error_code ec;
    if (fs::exists(p, ec)) return p.wstring();
    return (fs::path(L"shaders") / fileName).wstring();
}

bool CompileShader(const wchar_t* fileName, const char* entry, const char* target, ID3DBlob** outBlob,
                   const D3D_SHADER_MACRO* defines)
{
    std::wstring path = ResolveShaderPath(fileName);
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
#ifdef _DEBUG
    flags |= D3DCOMPILE_DEBUG;
#endif
    ComPtr<ID3DBlob> code;
    ComPtr<ID3DBlob> errors;
    HRESULT hr = D3DCompileFromFile(path.c_str(), defines, D3D_COMPILE_STANDARD_FILE_INCLUDE, entry, target, flags, 0,
                                    code.GetAddressOf(), errors.GetAddressOf());
    if (FAILED(hr))
    {
        LogError("Shader compile failed: %ls [%s, %s] hr=0x%08X\n%s", path.c_str(), entry, target,
                 static_cast<unsigned>(hr),
                 errors ? static_cast<const char*>(errors->GetBufferPointer()) : "(file not found?)");
        return false;
    }
    *outBlob = code.Detach();
    return true;
}

bool CreateVertexShader(ID3D11Device* device, const wchar_t* fileName, const char* entry, ID3D11VertexShader** out,
                        ID3DBlob** outBytecode, const D3D_SHADER_MACRO* defines)
{
    ComPtr<ID3DBlob> blob;
    if (!CompileShader(fileName, entry, "vs_5_0", blob.GetAddressOf(), defines)) return false;
    if (FAILED(device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, out)))
        return false;
    if (outBytecode) *outBytecode = blob.Detach();
    return true;
}

bool CreatePixelShader(ID3D11Device* device, const wchar_t* fileName, const char* entry, ID3D11PixelShader** out,
                       const D3D_SHADER_MACRO* defines)
{
    ComPtr<ID3DBlob> blob;
    if (!CompileShader(fileName, entry, "ps_5_0", blob.GetAddressOf(), defines)) return false;
    return SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, out));
}

bool CreateComputeShader(ID3D11Device* device, const wchar_t* fileName, const char* entry, ID3D11ComputeShader** out,
                         const D3D_SHADER_MACRO* defines)
{
    ComPtr<ID3DBlob> blob;
    if (!CompileShader(fileName, entry, "cs_5_0", blob.GetAddressOf(), defines)) return false;
    return SUCCEEDED(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, out));
}
