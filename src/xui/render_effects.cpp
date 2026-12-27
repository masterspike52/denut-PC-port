#include <cmath>

#include "xui/render.h"
#include "xui/render_dc.h"

using namespace xui;

struct XuiEffectRenderData // 36 bytes on the Xbox
{
    D3DSurface* target;
    D3DTexture* texture; // 0x04
    void* brush;         // 0x08, of the texture
    int32_t madeWidth;   // 0x0C, of the target and the texture, in pixels
    int32_t madeHeight;  // 0x10
    int32_t width;       // 0x14, the element's, in its own units
    int32_t height;      // 0x18
    D3DSurface* oldTarget; // 0x1C, while it's drawn into
    D3DSurface* oldDepth;  // 0x20
};

namespace
{
constexpr uint32_t kFormatA8R8G8B8 = 0x18280186;
constexpr uint32_t kTypeTexture = 3; // D3DRTYPE_TEXTURE

void FreeTarget(XuiEffectRenderData* data)
{
    D3DResource_Release(data->target);
    D3DResource_Release(data->texture);
    XuiBrush_Delete(data->brush);
    data->target = nullptr;
    data->texture = nullptr;
    data->brush = nullptr;
    data->madeWidth = 0;
    data->madeHeight = 0;
}
} // namespace

// 0x82A5A5C8
int32_t XuiElement_OnMessage1_helper_82A5A5C8(void* dc, XuiEffectRenderData** data, int32_t width, int32_t height)
{
    auto* made = new XuiEffectRenderData{};
    const int32_t result = XuiElement_shared_82A58088(dc, made, width, height);
    if (result < 0)
    {
        XuiElementData_FreeEffectRenderData(made);
        made = nullptr;
    }
    *data = made;
    return result;
}

// 0x82A58088. Makes the target and the texture again when they're too small.
int32_t XuiElement_shared_82A58088(void* dc, XuiEffectRenderData* data, int32_t width, int32_t height)
{
    data->width = width;
    data->height = height;
    const auto pixelWidth = static_cast<int32_t>(std::ceil(static_cast<float>(width) * Layout_PixelsPerUnit()));
    const auto pixelHeight = static_cast<int32_t>(std::ceil(static_cast<float>(height) * Layout_PixelsPerUnit()));
    if (data->madeWidth >= pixelWidth && data->madeHeight >= pixelHeight)
        return 0;
    FreeTarget(data);
    int32_t result = kXuiErrorArgument;
    if (dc && width > 0 && height > 0)
    {
        data->madeWidth = (pixelWidth + 31) & ~31;
        data->madeHeight = (pixelHeight + 31) & ~31;
        const auto madeWidth = static_cast<uint32_t>(data->madeWidth);
        const auto madeHeight = static_cast<uint32_t>(data->madeHeight);
        const D3DSurfaceParameters parameters{0, 0xFFFFFFFF, 0};
        data->target = D3DDevice_CreateSurface(madeWidth, madeHeight, kFormatA8R8G8B8, 0, &parameters);
        data->texture = D3DDevice_CreateTexture(madeWidth, madeHeight, 1, 1, 0, kFormatA8R8G8B8, 0, kTypeTexture);
        result = data->target && data->texture ? XuiTexture_CreateFromD3DTexture(data->texture, &data->brush)
                                               : kXuiErrorMemory;
    }
    if (result < 0)
    {
        FreeTarget(data);
        data->width = 0;
        data->height = 0;
    }
    return result;
}

// 0x82A57FE0
void XuiElementData_FreeEffectRenderData(XuiEffectRenderData* data)
{
    if (!data)
        return;
    FreeTarget(data);
    D3DResource_Release(data->oldTarget);
    D3DResource_Release(data->oldDepth);
    delete data;
}

// 0x82A58248
int32_t XuiElement_OnMessage1_helper_82A58248(void* dc, XuiEffectRenderData* data)
{
    constexpr uint32_t kClearColour = 0xF; // D3DCLEAR_TARGET, all channels
    if (!dc)
        return kXuiErrorArgument;
    DeviceContext& context = *ContextOf(dc);
    SetRenderTarget(context, data->target, &data->oldTarget);
    data->oldDepth = static_cast<D3DSurface*>(context.device->depthStencilSurface);
    D3DResource_AddRef(data->oldDepth);
    D3DDevice_SetDepthStencilSurface(context.device, nullptr);
    D3DDevice_Clear(context.device, 0, nullptr, kClearColour, 0, 1.0f, 0, false);
    return 0;
}

// 0x82A583A8
int32_t XuiElement_OnMessage1_helper_82A583A8(void* dc, XuiEffectRenderData* data)
{
    if (!dc)
        return kXuiErrorArgument;
    DeviceContext& context = *ContextOf(dc);
    D3DDevice_Resolve(context.device, 0, nullptr, data->texture, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
    if (data->oldTarget)
    {
        SetRenderTarget(context, data->oldTarget, nullptr);
        D3DResource_Release(data->oldTarget);
        data->oldTarget = nullptr;
    }
    if (data->oldDepth)
    {
        D3DDevice_SetDepthStencilSurface(context.device, data->oldDepth);
        D3DResource_Release(data->oldDepth);
        data->oldDepth = nullptr;
    }
    return 0;
}

// 0x82A584A8
int32_t XuiElement_Render_helper_82A584A8(void* dc, XuiEffectRenderData* data)
{
    constexpr uint32_t kClampBoth = 0xA;
    const int32_t result = ComObject_CallVf8(dc, data->brush, kClampBoth);
    if (result < 0)
        return result;
    const float centre = Common_util_82A53530(dc);
    const auto width = static_cast<float>(data->width);
    const auto height = static_cast<float>(data->height);
    const float u = width * Layout_PixelsPerUnit() / static_cast<float>(data->madeWidth);
    const float v = height * Layout_PixelsPerUnit() / static_cast<float>(data->madeHeight);
    const XuiTexturedVertex vertices[4] = {{-centre, height - centre, 0.0f, v},
                                           {-centre, -centre, 0.0f, 0.0f},
                                           {width - centre, height - centre, u, v},
                                           {width - centre, -centre, u, 0.0f}};
    Common_util_82A534C8(dc, 1, 2, vertices, 4);
    return result;
}
