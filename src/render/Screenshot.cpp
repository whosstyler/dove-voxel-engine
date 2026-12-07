#include "render/Screenshot.h"

#include <wincodec.h>

#include <vector>

#include "core/Log.h"
#include "render/ShaderUtil.h"

namespace
{
bool WritePng(const wchar_t* path, UINT width, UINT height, const std::vector<uint8_t>& bgr)
{
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return false;
    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(stream.GetAddressOf()))) return false;
    if (FAILED(stream->InitializeFromFilename(path, GENERIC_WRITE))) return false;
    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf()))) return false;
    if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) return false;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    if (FAILED(encoder->CreateNewFrame(frame.GetAddressOf(), props.GetAddressOf()))) return false;
    if (FAILED(frame->Initialize(props.Get()))) return false;
    if (FAILED(frame->SetSize(width, height))) return false;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    if (FAILED(frame->SetPixelFormat(&format)) || format != GUID_WICPixelFormat24bppBGR) return false;
    const UINT stride = width * 3;
    if (FAILED(frame->WritePixels(height, stride, stride * height, const_cast<BYTE*>(bgr.data())))) return false;
    if (FAILED(frame->Commit())) return false;
    return SUCCEEDED(encoder->Commit());
}
} // namespace

bool SaveTextureToPng(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* texture, const wchar_t* path)
{
    D3D11_TEXTURE2D_DESC desc;
    texture->GetDesc(&desc);
    bool bgraSource;
    switch (desc.Format)
    {
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: bgraSource = false; break;
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: bgraSource = true; break;
    default: LogError("Screenshot: unsupported format %d", static_cast<int>(desc.Format)); return false;
    }

    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, staging.GetAddressOf())))
    {
        LogError("Screenshot: failed to create the staging texture");
        return false;
    }
    ctx->CopyResource(staging.Get(), texture);

    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;
    std::vector<uint8_t> bgr(static_cast<size_t>(desc.Width) * desc.Height * 3);
    for (UINT y = 0; y < desc.Height; ++y)
    {
        const uint8_t* src = static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch;
        uint8_t* dst = &bgr[static_cast<size_t>(y) * desc.Width * 3];
        for (UINT x = 0; x < desc.Width; ++x)
        {
            dst[x * 3 + 0] = bgraSource ? src[x * 4 + 0] : src[x * 4 + 2];
            dst[x * 3 + 1] = src[x * 4 + 1];
            dst[x * 3 + 2] = bgraSource ? src[x * 4 + 2] : src[x * 4 + 0];
        }
    }
    ctx->Unmap(staging.Get(), 0);

    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED); // RPC_E_CHANGED_MODE: already initialised, fine
    bool ok = WritePng(path, desc.Width, desc.Height, bgr);
    if (SUCCEEDED(co)) CoUninitialize();
    if (ok) LogInfo("Saved screenshot %ls (%ux%u)", path, desc.Width, desc.Height);
    else LogError("Screenshot: failed to write %ls", path);
    return ok;
}
