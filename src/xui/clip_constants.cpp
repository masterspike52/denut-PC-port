#include "xui/clip_constants.h"

#include <algorithm>

#include "libraries/d3d.h"

namespace xui
{
void SetClipConstants(D3DDevice* device)
{
    float planes[kClipPlanes][4] = {};
    for (uint32_t i = 0; i < kClipPlanes; ++i)
    {
        if (device->clipping & (1u << i))
            std::copy_n(device->clipPlanes[i], 4, planes[i]);
    }
    D3DDevice_SetVertexShaderConstantF(device, kClipPlaneConstants, planes[0], kClipPlanes, 0);
}
} // namespace xui
