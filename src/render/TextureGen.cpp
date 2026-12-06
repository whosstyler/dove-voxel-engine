// STUB - replaced by the sky/post agent.
#include "render/TextureGen.h"

bool CreateBlockTextureArray(ID3D11Device*, ID3D11DeviceContext*, ID3D11ShaderResourceView** outSrv)
{
    *outSrv = nullptr;
    return true;
}

void GetTextureAverageColor(int, float outRgb[3])
{
    outRgb[0] = outRgb[1] = outRgb[2] = 0.5f;
}
