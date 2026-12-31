#include "game/post_process.h"

#include <algorithm>
#include <cmath>

#include "core/memory.h"
#include "core/thread_registry.h"
#include "core/xmem.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/entity_math.h"
#include "game/global_shaders.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "platform/platform.h"
#include "render/renderer.h"

D3DTexture g_screenTexture;           // 0x82DF03C8
D3DTexture g_depthTexture;             // 0x82DF03FC
D3DTexture g_depthAsColourTexture;     // 0x82DF0430
D3DTexture g_viewportDepthTexture;     // 0x82DF0464
D3DTexture g_viewportDepthAsColour;    // 0x82DF0498
D3DTexture g_fullScreenCopy;           // 0x82DF04CC
D3DTexture g_halfWidthCopy;            // 0x82DF0500
D3DTexture g_topHalfCopy;              // 0x82DF0534
D3DTexture g_bottomHalfCopy;           // 0x82DF0568
D3DSurface* g_postColourTarget;        // 0x82DF059C
D3DSurface* g_postDepthTarget;         // 0x82DF05A0
D3DTexture g_downscaledTextures[5];    // 0x82DF05A4
D3DSurface* g_downscaledTargets[5];    // 0x82DF06A8
D3DSurface* g_savedRenderTarget;       // 0x82DF06BC
D3DSurface* g_savedDepthTarget;        // 0x82DF06C0
D3DTexture g_photoTexture;             // 0x82DF06C4
D3DTexture g_chameleonDepthView;       // 0x82DF0B88
D3DTexture g_depthColourView;          // 0x82DF0BBC
D3DTexture g_ghostBlocksDepthView;     // 0x82DF0BFC
D3DRect g_clearedRect;                 // 0x82DF06F8
uint32_t g_largeBufferSize;            // 0x82DF0708
uint8_t* g_largeBuffer;                // 0x82DF070C
uint32_t g_screenBufferSize;           // 0x82DF0710
uint8_t* g_screenBuffer;               // 0x82DF0714
uint32_t g_photoBufferSize;            // 0x82DF0718
uint8_t* g_photoTextureBuffer;         // 0x82DF071C
uint32_t g_depthBufferSize;            // 0x82DF0730
uint8_t* g_depthBuffer;                // 0x82DF0734
uint32_t g_viewportDepthSize[2];       // 0x82DF0738
uint32_t g_viewportDepthColourSize[2]; // 0x82DF0740
int32_t g_postBuffersMade;             // 0x82DF0748
void* g_lentVirtualBlock;              // 0x82DF0720
void* g_lentPhysicalBlock;             // 0x82DF0724
uint8_t* g_largeBufferCursor;          // 0x82DF0728
bool g_mayLendPhysical;                // 0x82DF072C

namespace
{
constexpr uint32_t kFormatA8R8G8B8 = 0x18280186;
constexpr uint32_t kFormatX8R8G8B8 = 0x28280086;
constexpr uint32_t kDepthFormat = 0x1A220197;
constexpr uint32_t kNoMipOffset = 0xFFFFFFFF;
constexpr uint32_t kPhysicalProtect = 0x404;
constexpr uint32_t kUpperViewHeight = 352; // of the 720 lines, in a stacked split screen
constexpr uint32_t kEdramTileSize = 0x1400; // one 80x16 tile of 32-bit pixels

// Fills a one-level texture header and returns the size of its base level.
uint32_t SetTextureHeader(D3DTexture* texture, uint32_t width, uint32_t height, uint32_t format, uint32_t mipOffset)
{
    uint32_t baseSize = 0;
    XGSetTextureHeader(width, height, 1, 0, format, 0, 0, mipOffset, 0, texture, &baseSize, nullptr);
    return baseSize;
}

uint8_t* AllocBuffer(uint32_t size, uint32_t alignment)
{
    return static_cast<uint8_t*>(XMem_AllocPhysical(size, alignment, kPhysicalProtect));
}

constexpr uint32_t kTriangleList = 4;
constexpr uint32_t kQuadList = 13;
constexpr uint64_t kConstants0To3 = 1ull << 63;
constexpr uint64_t kConstants0To7 = 3ull << 62;
constexpr uint64_t kConstants8To11 = 1ull << 61;

constexpr uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

uint32_t Truncate(float value)
{
    return static_cast<uint32_t>(static_cast<int64_t>(value));
}

void SetConstant(float* constant, float x, float y, float z, float w)
{
    constant[0] = x;
    constant[1] = y;
    constant[2] = z;
    constant[3] = w;
}

// depthStencil's bit 1 follows depthEnabled only while depthStencilSurface is set.
void SetDepthTest(D3DDevice* device, uint32_t value)
{
    device->depthEnabled = value;
    device->depthStencil = (device->depthStencil & ~2u) | (((device->depthStencilSurface ? value : 0) & 1) << 1);
    device->dirtyStates |= 0x20800;
}

// colourWriteMasks's low four bits follow colourWriteMask while renderTarget is set.
void SetColourWriteEnable(D3DDevice* device, uint32_t value)
{
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | ((device->renderTarget ? value : 0) & 0xF);
    device->dirtyStates |= 1ull << 37;
}

// Sets the 3-bit fields at bits 10 and 13 of the sampler's fetch word 0, dirtying the sampler after each.
void SetSamplerAddressModes(D3DDevice* device, uint32_t sampler, uint32_t first, uint32_t second)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~0x1C00u) | ((first & 7) << 10);
    device->dirtyFetchConstants |= SamplerBit(sampler);
    fetch = (fetch & ~0xE000u) | ((second & 7) << 13);
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

// Pixel (0, 0) to (width, height) of the target onto clip space, as rows transposed into vertex constants 0 to 3.
void SetTargetToClip(D3DDevice* device, uint32_t width, uint32_t height)
{
    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);
    const float inverseWidth = 1.0f / w;
    const float inverseHeight = 1.0f / -h;
    const float constants[4][4] = {
        {inverseWidth * 2.0f, 0.0f, 0.0f, -(inverseWidth * w)},
        {0.0f, inverseHeight * 2.0f, 0.0f, -(h * inverseHeight)},
        {0.0f, 0.0f, -0.005f, 0.5f},
        {0.0f, 0.0f, 0.0f, 1.0f},
    };
    D3DDevice_SetVertexShaderConstantF(device, 0, &constants[0][0], 4, kConstants0To3);
}
} // namespace

// 0x821B7FC0
D3DTexture* PostProcess_LargeBufferTexture(D3DTexture* header, uint32_t width, uint32_t height, uint32_t format,
                                           uint32_t offset, uint32_t* baseSize)
{
    XGSetTextureHeader(width, height, 1, 0, format, 0, 0, kNoMipOffset, 0, header, baseSize, nullptr);
    XGOffsetResourceAddress(header, g_largeBuffer + offset);
    return header;
}

// 0x82301128. The Xbox takes the base address from g_depthTexture's header, which PostProcess_CreateBuffers set to
// g_depthBuffer.
WorldQuadLists* WorldQuadLists_Create()
{
    auto* const object = static_cast<WorldQuadLists*>(Mem_Alloc(sizeof(WorldQuadLists)));
    object->quadLists = nullptr;
    D3DSurfaceDesc desc;
    D3DTexture_GetLevelDesc(&g_depthTexture, 0, &desc);
    XGSetTextureHeader(desc.width, desc.height, 1, 0, kFormatA8R8G8B8, 0, 0, 0, desc.width * 4, &g_depthColourView, nullptr,
                       nullptr);
    XGOffsetResourceAddress(&g_depthColourView, g_depthBuffer);
    return object;
}

namespace
{
// Large enough for any picture size, so that what points into them still does after a change of it.
void AllocateBuffers()
{
    D3DTexture largest;
    const uint32_t most = SetTextureHeader(&largest, kMostDisplayWidth, kMostDisplayHeight, kFormatA8R8G8B8, kNoMipOffset);
    g_largeBufferSize = most * 2;
    g_largeBuffer = AllocBuffer(g_largeBufferSize, 0x1000);
    g_screenBuffer = AllocBuffer(most, 0x1000);
    g_depthBuffer = AllocBuffer(most, 0x1000);
    g_photoBufferSize = SetTextureHeader(&g_photoTexture, kMenuCanvasWidth, kLayoutHeight, kFormatX8R8G8B8, 0);
    g_photoTextureBuffer = AllocBuffer(g_photoBufferSize, 0x1000);
    XGOffsetResourceAddress(&g_photoTexture, g_photoTextureBuffer);
}

// What the buffers held goes too, or the card would keep every size's pictures.
void ReleaseTargets()
{
    render::DropContents(g_largeBuffer, g_largeBufferSize);
    render::DropContents(g_screenBuffer, g_largeBufferSize / 2);
    render::DropContents(g_depthBuffer, g_largeBufferSize / 2);
    D3DResource_Release(g_postColourTarget);
    D3DResource_Release(g_postDepthTarget);
    for (D3DSurface* const target : g_downscaledTargets)
        D3DResource_Release(target);
}

// The depth buffer's memory seen as colours, with a pitch of 4 bytes a pixel.
void ViewDepthAsColour(D3DTexture* view, uint32_t width, uint32_t height)
{
    XGSetTextureHeader(width, height, 1, 0, kFormatA8R8G8B8, 0, 0, 0, width * 4, view, nullptr, nullptr);
    XGOffsetResourceAddress(view, g_depthBuffer);
}
} // namespace

// 0x822E8660. It may be called again, for a picture of another size.
void PostProcess_CreateBuffers()
{
    if (g_postBuffersMade)
        ReleaseTargets();
    else
        AllocateBuffers();
    g_postBuffersMade = 1;

    // The Xbox has 1280x720 in all of these; here they follow the picture, except for the photo.
    const uint32_t width = g_displaySettings.width;
    const uint32_t height = g_displaySettings.height;
    const uint32_t upperHeight = height * kUpperViewHeight / kLayoutHeight;
    const uint32_t screenSize = SetTextureHeader(&g_screenTexture, width, height, kFormatA8R8G8B8, kNoMipOffset);
    g_screenBufferSize = screenSize;
    XGOffsetResourceAddress(&g_screenTexture, g_screenBuffer);

    // The smaller textures are placed so they end where g_screenBuffer ends.
    SetTextureHeader(&g_fullScreenCopy, width, height, kFormatA8R8G8B8, kNoMipOffset);
    XGOffsetResourceAddress(&g_fullScreenCopy, g_screenBuffer);
    uint32_t size = SetTextureHeader(&g_halfWidthCopy, width / 2, height, kFormatA8R8G8B8, kNoMipOffset);
    XGOffsetResourceAddress(&g_halfWidthCopy, g_screenBuffer + g_screenBufferSize - size);
    size = SetTextureHeader(&g_topHalfCopy, width, upperHeight, kFormatA8R8G8B8, kNoMipOffset);
    XGOffsetResourceAddress(&g_topHalfCopy, g_screenBuffer + g_screenBufferSize - size);
    size = SetTextureHeader(&g_bottomHalfCopy, width, height - upperHeight, kFormatA8R8G8B8, kNoMipOffset);
    XGOffsetResourceAddress(&g_bottomHalfCopy, g_screenBuffer + g_screenBufferSize - size);

    g_depthBufferSize = screenSize;
    SetTextureHeader(&g_depthTexture, width, height, kDepthFormat, kNoMipOffset);
    XGOffsetResourceAddress(&g_depthTexture, g_depthBuffer);
    SetTextureHeader(&g_depthAsColourTexture, width, height, kFormatA8R8G8B8, kNoMipOffset);
    XGOffsetResourceAddress(&g_depthAsColourTexture, g_depthBuffer);
    g_viewportDepthTexture = g_depthTexture;
    g_viewportDepthAsColour = g_depthAsColourTexture;
    g_viewportDepthSize[0] = width;
    g_viewportDepthSize[1] = height;
    g_viewportDepthColourSize[0] = width;
    g_viewportDepthColourSize[1] = height;
    for (D3DTexture* const view : {&g_depthColourView, &g_ghostBlocksDepthView, &g_chameleonDepthView})
        ViewDepthAsColour(view, width, height); // worlds only set these when they're made

    // The colour surfaces sit in EDRAM after the first one, which is as many tiles as a screen-size target.
    D3DSurfaceParameters parameters = {};
    g_postDepthTarget = D3DDevice_CreateSurface(width, height, kDepthFormat, 0, &parameters);
    const uint32_t tiles = ((height + 15) & ~15u) * ((width + 79) / 80 * 80) * 4 / kEdramTileSize;
    parameters.base = tiles;
    g_postColourTarget = D3DDevice_CreateSurface(width, height, kFormatA8R8G8B8, 0, &parameters);

    // Five downsampled targets, 1/2 to 1/32 of the screen, packed one after another.
    uint32_t offset = 0;
    for (int32_t i = 0; i < 5; ++i)
    {
        const uint32_t divisor = 2u << i;
        D3DTexture header;
        uint32_t baseSize = 0;
        g_downscaledTextures[i] = *PostProcess_LargeBufferTexture(&header, width / divisor, height / divisor,
                                                          kFormatA8R8G8B8, offset, &baseSize);
        parameters.colorExpBias = 0;
        parameters.base = tiles * 2;
        g_downscaledTargets[i] = D3DDevice_CreateSurface(width / divisor, height / divisor, kFormatA8R8G8B8, 0, &parameters);
        offset += baseSize;
    }
}

// 0x822E8F38. Keeps the device's targets with a reference each, clears the rectangle and sets the UI render states.
void Render_SaveTargetsAndClear(const D3DRect* rect)
{
    g_clearedRect = *rect;
    D3DSurface* target = g_device->renderTarget;
    if (target)
        D3DResource_AddRef(target);
    g_savedRenderTarget = target;
    D3DSurface* depth = static_cast<D3DSurface*>(g_device->depthStencilSurface);
    if (depth)
        D3DResource_AddRef(depth);
    g_savedDepthTarget = depth;
    D3DDevice_Clear(g_device, 1, rect, 0x3F, 0, g_usesReversedDepth ? 0.0f : 1.0f, 0, false);
    D3DDevice_SetAlphaBlendEnable(g_device, 0);

    D3DDevice* device = g_device;
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 5.0f / 255.0f;
    device->dirtyStates |= 0x8000000;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
}

// 0x822E90C0. Resolves into the texture, then puts back the targets Render_SaveTargetsAndClear kept.
void Render_ResolveAndRestoreTargets(D3DTexture* texture)
{
    D3DDevice_Resolve(g_device, 0x300, nullptr, texture, nullptr, 0, 0, nullptr, g_usesReversedDepth ? 0.0f : 1.0f, 0,
                      nullptr);
    if (g_savedRenderTarget)
    {
        D3DDevice_SetRenderTarget(g_device, 0, g_savedRenderTarget);
        D3DResource_Release(g_savedRenderTarget);
    }
    if (g_savedDepthTarget)
    {
        D3DDevice_SetDepthStencilSurface(g_device, g_savedDepthTarget);
        D3DResource_Release(g_savedDepthTarget);
    }
}

// 0x822E8AE8
D3DTexture* PostProcess_GetViewportCopy(const D3DViewport* viewport)
{
    if (viewport->width != g_displaySettings.width)
        return &g_halfWidthCopy;
    if (viewport->height == g_displaySettings.height)
        return &g_fullScreenCopy;
    return viewport->y ? &g_bottomHalfCopy : &g_topHalfCopy;
}

// 0x821FFF38
D3DTexture* PostProcess_GetCurrentViewportCopy(int32_t lower)
{
    Viewport_ApplyAspect();
    const uint32_t width = g_currentViewport.width;
    Viewport_ApplyAspect();
    if (width != g_displaySettings.width)
        return &g_halfWidthCopy;
    if (g_currentViewport.height == g_displaySettings.height)
        return &g_fullScreenCopy;
    return lower ? &g_bottomHalfCopy : &g_topHalfCopy;
}

// 0x82208B50. Off the main thread it's handed back as it is; otherwise it's resized to the aspect viewport when that
// changed, ending where g_depthBuffer ends.
D3DTexture* PostProcess_GetViewportDepth()
{
    if (ThreadRegistry_GetSlot(platform::CurrentThreadId()) != 0)
        return &g_viewportDepthTexture;
    Viewport_ApplyAspect();
    const uint32_t width = g_currentViewport.width;
    Viewport_ApplyAspect();
    const uint32_t height = g_currentViewport.height;
    if (width != g_viewportDepthSize[0] || height != g_viewportDepthSize[1])
    {
        g_viewportDepthSize[1] = height;
        g_viewportDepthSize[0] = width;
        const uint32_t size = SetTextureHeader(&g_viewportDepthTexture, width, height, kDepthFormat, kNoMipOffset);
        XGOffsetResourceAddress(&g_viewportDepthTexture, g_depthBuffer + (g_depthBufferSize - size));
    }
    return &g_viewportDepthTexture;
}

// 0x821C2E08. As PostProcess_GetViewportDepth, for g_viewportDepthAsColour and its size in g_viewportDepthColourSize.
D3DTexture* PostProcess_GetViewportDepthAsColour()
{
    if (ThreadRegistry_GetSlot(platform::CurrentThreadId()) != 0)
        return &g_viewportDepthAsColour;
    Viewport_ApplyAspect();
    const uint32_t width = g_currentViewport.width;
    Viewport_ApplyAspect();
    const uint32_t height = g_currentViewport.height;
    if (width != g_viewportDepthColourSize[0] || height != g_viewportDepthColourSize[1])
    {
        g_viewportDepthColourSize[1] = height;
        g_viewportDepthColourSize[0] = width;
        const uint32_t size = SetTextureHeader(&g_viewportDepthAsColour, width, height, kFormatA8R8G8B8, kNoMipOffset);
        XGOffsetResourceAddress(&g_viewportDepthAsColour, g_depthBuffer + (g_depthBufferSize - size));
    }
    return &g_viewportDepthAsColour;
}

// 0x822E9CF0
void PostProcess_SetBox3x3Constants(D3DDevice* device, float stepX, float stepY)
{
    constexpr float kNinth = 1.0f / 9.0f; // flt_8210A008
    // The first step's w is 1, the rest 0.
    const float steps[8][4] = {
        {stepX, 0.0f, 0.0f, 1.0f},   {-stepX, 0.0f, 0.0f, 0.0f}, {0.0f, stepY, 0.0f, 0.0f},
        {0.0f, -stepY, 0.0f, 0.0f},  {stepX, stepY, 0.0f, 0.0f}, {-stepX, stepY, 0.0f, 0.0f},
        {stepX, -stepY, 0.0f, 0.0f}, {-stepX, -stepY, 0.0f, 0.0f},
    };
    D3DDevice_SetPixelShaderConstantF(device, 0, steps[0], 8, kConstants0To7);
    device->pixelConstant8[0] = kNinth;
    device->pixelConstant8[1] = kNinth;
    device->pixelConstant8[2] = kNinth;
    device->pixelConstant8[3] = 0.0f;
    device->dirtyPixelConstants |= kConstants8To11;
}

// 0x822E9DF8
void PostProcess_SetGaussianBlurConstants(D3DDevice* device, float sigma, int32_t vertical, float size, int32_t wide)
{
    static constexpr float kNarrowTaps[4] = {1.0f, 2.0f, 3.0f, 4.0f}; // unk_82112850
    static constexpr float kWideTaps[4] = {1.5f, 3.5f, 5.5f, 7.5f};   // unk_82112860
    const float* const taps = wide ? kWideTaps : kNarrowTaps;
    const float variance = sigma * sigma;
    const float twiceVariance = variance * 2.0f;
    const float scale = 1.0f / std::sqrt(variance * 6.2831855f);
    float weights[12] = {}; // the Xbox leaves the last three unset
    for (int32_t i = -4; i < 5; ++i)
    {
        const float x = static_cast<float>(i);
        weights[i + 4] = static_cast<float>(std::exp(static_cast<double>(-(x * x / twiceVariance)))) * scale;
    }

    const float step = 1.0f / size;
    float offsets[8][4] = {};
    const int32_t axis = vertical ? 1 : 0;
    for (int32_t k = 0; k < 4; ++k)
    {
        const float offset = taps[k] * step;
        offsets[3 - k][axis] = -offset;
        offsets[4 + k][axis] = offset;
    }
    D3DDevice_SetPixelShaderConstantF(device, 0, &offsets[0][0], 8, kConstants0To7);
    D3DDevice_SetPixelShaderConstantF(device, 8, weights, 3, kConstants8To11);
}

// 0x822EB5E0. One triangle from clip 0 to 2 on each axis, UVs 0 to 2.
void Render_DrawScreenTriangle(D3DDevice* device, uint32_t width, uint32_t height)
{
    auto* const vertices = static_cast<float*>(D3DDevice_BeginVertices(device, kTriangleList, 3, 16));
    if (!vertices)
        return;
    const float data[12] = {0.0f, 0.0f, 0.0f, 0.0f, static_cast<float>(width) * 2.0f, 0.0f, 2.0f, 0.0f,
                            0.0f, static_cast<float>(height) * 2.0f, 0.0f, 2.0f};
    std::copy(data, data + 12, vertices);
    device->commandPosition = device->verticesEnd;
}

// 0x822EB2A0. Blurs source across then down into dest at half the level's size, through the target surface.
void PostProcess_GaussianBlur(D3DDevice* device, int32_t level, int32_t width, int32_t height, D3DTexture* source,
                              D3DTexture* dest, D3DSurface* target, float gain, float sigma)
{
    const int32_t levelWidth = width / (1 << level);
    const uint32_t halfWidth = static_cast<uint32_t>(levelWidth / 2);
    const uint32_t halfHeight = static_cast<uint32_t>(height / (1 << level) / 2);
    D3DDevice_SetRenderTarget(device, 0, target);
    const D3DViewport viewport{0, 0, halfWidth, halfHeight, 1.0f, 0.0f}; // minZ 1, maxZ 0 as the Xbox has them
    D3DDevice_SetViewport(device, &viewport);
    D3DDevice_SetTexture(device, 0, source, SamplerBit(0));
    SetTargetToClip(device, halfWidth, halfHeight);
    const D3DRect rect{0, 0, static_cast<int32_t>(halfWidth), static_cast<int32_t>(halfHeight)};
    D3DDevice_DiscardTargets(device, 1); // port only

    SetConstant(device->pixelConstant11, gain, gain, gain, 1.0f);
    device->dirtyPixelConstants |= kConstants8To11;
    PostProcess_SetGaussianBlurConstants(device, sigma, 0, static_cast<float>(levelWidth), 1);
    Render_DrawScreenTriangle(device, halfWidth, halfHeight);
    D3DDevice_Resolve(device, 0, &rect, dest, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    D3DDevice_SetTexture(device, 0, dest, SamplerBit(0));
    SetConstant(device->pixelConstant11, 1.0f, 1.0f, 1.0f, 1.0f);
    device->dirtyPixelConstants |= kConstants8To11;
    PostProcess_SetGaussianBlurConstants(device, sigma, 1, static_cast<float>(halfHeight), 0);
    Render_DrawScreenTriangle(device, halfWidth, halfHeight);
    D3DDevice_Resolve(device, 0, &rect, dest, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
}

// 0x822EB6A8. A quad over the whole target through the identity, with culling off for it.
void PostProcess_DrawFullTargetQuad(D3DDevice* device)
{
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetDepthTest(device, 0);
    device->halfPixelOffset |= 1;
    device->dirtyMiscStates |= 1ull << 35;
    device->vertexDeclaration = g_position2TextureX2Decl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_textureX2VertexShader);
    D3DDevice_SetVertexShaderConstantF(device, 0, &g_identityMatrix.r[0].x, 4, kConstants0To3);
    if (auto* const vertices = static_cast<float*>(D3DDevice_BeginVertices(device, kQuadList, 4, 24)))
    {
        device->commandPosition = device->verticesEnd;
        const float data[24] = {-1.0f, 1.0f,  0.0f, 0.0f, 0.0f, 0.0f, 1.0f,  1.0f,  1.0f, 0.0f, 1.0f, 0.0f,
                                1.0f,  -1.0f, 1.0f, 1.0f, 1.0f, 1.0f, -1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f};
        std::copy(data, data + 24, vertices);
    }
    SetDepthTest(device, 1);
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= 1ull << 35;
}

// 0x822EAA00. The glow is pulled out at half size, blurred down four levels, then laid over the target from all four.
void PostProcess_DrawBloom(const RenderFrameMessage* message, D3DTexture* texture, float extract, float gain,
                             float bloom, float sigma, float antiWhiting, float tint)
{
    D3DDevice* const device = message->drawContext->device;
    const uint32_t width = Truncate(device->viewport[2]);
    const uint32_t height = Truncate(device->viewport[3]);
    const D3DViewport saved{Truncate(device->viewport[0]), Truncate(device->viewport[1]), width, height,
                            device->viewport[4], device->viewport[5]};

    // The Xbox places each level at the previous level's size, not after all of them.
    D3DTexture levels[5];
    uint32_t baseSize = 0;
    for (int32_t i = 0; i < 5; ++i)
    {
        const uint32_t divisor = 2u << i;
        D3DTexture header;
        levels[i] = *PostProcess_LargeBufferTexture(&header, width / divisor, height / divisor, kFormatA8R8G8B8,
                                                    baseSize, &baseSize);
    }
    D3DSurface* const target = device->renderTarget;
    if (target)
        D3DResource_AddRef(target);
    for (uint32_t sampler = 0; sampler < 5; ++sampler)
        SetSamplerAddressModes(device, sampler, 2, 2);

    D3DDevice_SetAlphaBlendEnable(device, 0);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    SetDepthTest(device, 0);
    D3DDevice_SetTexture(device, 0, texture, SamplerBit(0));
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    device->vertexDeclaration = g_position2TextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_extractGlowPixelShader);

    const uint32_t halfWidth = width >> 1;
    const uint32_t halfHeight = height >> 1;
    const D3DViewport half{0, 0, halfWidth, halfHeight, 0.0f, 1.0f};
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetDepthTest(device, 0);
    device->halfPixelOffset |= 1;
    device->dirtyMiscStates |= 1ull << 35;
    SetConstant(device->pixelConstant0, extract, extract, extract, 0.0f);
    device->dirtyPixelConstants |= kConstants0To3;
    D3DDevice_SetRenderTarget(device, 0, g_downscaledTargets[0]);
    D3DDevice_DiscardTargets(device, 1); // port only
    D3DDevice_SetViewport(device, &half);
    SetTargetToClip(device, halfWidth, halfHeight);
    Render_DrawScreenTriangle(device, halfWidth, halfHeight);
    const D3DRect rect{0, 0, static_cast<int32_t>(halfWidth), static_cast<int32_t>(halfHeight)};
    D3DDevice_Resolve(device, 0, &rect, &levels[0], nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    D3DDevice_SetPixelShader(device, g_separableBlurPixelShader);
    for (int32_t i = 1; i < 5; ++i)
        PostProcess_GaussianBlur(device, i, static_cast<int32_t>(width), static_cast<int32_t>(height), &levels[i - 1],
                                 &levels[i], g_downscaledTargets[i], gain, sigma);

    SetDepthTest(device, 1);
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= 1ull << 35;
    for (uint32_t sampler = 0; sampler < 4; ++sampler)
        D3DDevice_SetTexture(device, sampler, &levels[sampler + 1], SamplerBit(sampler));
    D3DDevice_SetTexture(device, 4, texture, SamplerBit(4));
    for (uint32_t sampler = 0; sampler < 4; ++sampler)
        D3DDevice_SetSamplerMagFilter(device, sampler, 1);
    D3DDevice_SetSamplerMagFilter(device, 4, 0);
    // The Xbox releases the target without the null check it added it with.
    D3DDevice_SetRenderTarget(device, 0, target);
    if (target)
        D3DResource_Release(target);
    D3DDevice_SetViewport(device, &saved);

    if (antiWhiting > 0.0f)
    {
        D3DDevice_SetPixelShader(device, g_glowAntiWhitingPixelShader);
        SetConstant(device->pixelConstant1, antiWhiting, 0.0f, 0.0f, 0.0f);
        device->dirtyPixelConstants |= kConstants0To3;
    }
    else
    {
        D3DDevice_SetPixelShader(device, g_glowCompositePixelShader);
    }
    SetConstant(device->pixelConstant0, bloom, bloom * 1.2f, bloom * 1.6f, bloom * 2.0f);
    device->dirtyPixelConstants |= kConstants0To3;
    SetConstant(device->pixelConstant2, tint, tint, tint, 1.0f);
    device->dirtyPixelConstants |= kConstants0To3;
    // Port only: the Xbox always leaves the target's alpha, which the shaders write as it is.
    const bool isWhole = !saved.x && !saved.y && width == g_displaySettings.width && height == g_displaySettings.height;
    if (isWhole)
        D3DDevice_DiscardTargets(device, 1);
    SetColourWriteEnable(device, isWhole ? 15 : 7);
    PostProcess_DrawFullTargetQuad(device);
    SetColourWriteEnable(device, 15);
    for (uint32_t sampler = 0; sampler < 4; ++sampler)
        D3DDevice_SetTexture(device, sampler, nullptr, SamplerBit(sampler));
}

namespace
{
uint8_t* AlignUp(uint8_t* at, uint32_t alignment)
{
    const uintptr_t mask = alignment - 1;
    return reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(at) + mask) & ~mask);
}
} // namespace

// 0x822E9B58. False passes the request on to the normal allocator.
bool ReservedRegion_AllocLarge(void** out, uint32_t size, uint32_t alignment, bool physical, uint32_t protect)
{
    constexpr uint32_t kLargeSize = 0x300000;
    uint8_t* const at = AlignUp(g_largeBufferCursor, alignment);
    const bool fits = at + size <= g_largeBuffer + g_largeBufferSize;
    if (size > kLargeSize && !g_lentVirtualBlock && !physical && fits)
    {
        g_largeBufferCursor = at + size;
        g_lentVirtualBlock = at;
        *out = at;
        return true;
    }
    if (g_mayLendPhysical && size > kLargeSize && !g_lentPhysicalBlock && physical && protect == kPhysicalProtect && fits)
    {
        g_largeBufferCursor = at + size;
        g_lentPhysicalBlock = at;
        *out = at;
        return true;
    }
    return false;
}

// 0x822E9C38
bool ReservedRegion_Free(void* block)
{
    if (block == g_lentVirtualBlock)
    {
        g_lentVirtualBlock = nullptr;
        return true;
    }
    if (block == g_lentPhysicalBlock)
    {
        g_lentPhysicalBlock = nullptr;
        return true;
    }
    return false;
}

// 0x822E9860
int32_t D3DTexture_CreateFromImage(const void* data, uint32_t size, uint32_t width, uint32_t height, D3DTexture** out)
{
    constexpr int32_t kFail = static_cast<int32_t>(0x80004005); // E_FAIL
    constexpr uint32_t kMaxWidth = 1280;
    constexpr uint32_t kMaxHeight = 800;
    constexpr uint32_t kFilterLinear = 3;  // D3DX_FILTER_LINEAR
    constexpr uint32_t kDefault = 0xFFFFFFFF; // D3DX_DEFAULT
    D3DDevice* const device = g_device;
    D3DXImageInfo info{};
    if (D3DXGetImageInfoFromFileInMemory(data, size, &info) < 0 || info.width > kMaxWidth || info.height > kMaxHeight)
        return kFail;
    D3DDevice_BlockUntilIdle(g_device);
    g_xmemAllocHook = ReservedRegion_AllocLarge;
    g_lentVirtualBlock = nullptr;
    g_lentPhysicalBlock = nullptr;
    g_xmemFreeHook = ReservedRegion_Free;
    g_mayLendPhysical = false;
    g_largeBufferCursor = g_largeBuffer;
    const int32_t result = D3DXCreateTextureFromFileInMemoryEx(device, data, size, width, height, 1, 0, kFormatX8R8G8B8, 0,
                                                       kFilterLinear, kDefault, 0, nullptr, nullptr, out);
    g_xmemAllocHook = nullptr;
    g_xmemFreeHook = nullptr;
    return result;
}

// 0x822E9970. Loads the image into a scratch texture of the texture's size and format, then copies it across.
int32_t D3DTexture_LoadImage(const void* data, uint32_t size, D3DTexture* texture)
{
    constexpr int32_t kFail = static_cast<int32_t>(0x80004005); // E_FAIL
    constexpr uint32_t kMaxWidth = 1280;
    constexpr uint32_t kMaxHeight = 800;
    constexpr uint32_t kFilterLinear = 3;     // D3DX_FILTER_LINEAR
    constexpr uint32_t kDefault = 0xFFFFFFFF; // D3DX_DEFAULT
    D3DDevice* const device = g_device;
    D3DXImageInfo info{};
    if (D3DXGetImageInfoFromFileInMemory(data, size, &info) < 0 || info.width > kMaxWidth || info.height > kMaxHeight)
        return kFail;
    D3DDevice_BlockUntilIdle(g_device);
    D3DTexture* scratch = nullptr;
    g_xmemAllocHook = ReservedRegion_AllocLarge;
    g_lentVirtualBlock = nullptr;
    g_lentPhysicalBlock = nullptr;
    g_mayLendPhysical = true;
    g_xmemFreeHook = ReservedRegion_Free;
    g_largeBufferCursor = g_largeBuffer;
    XGTextureDesc desc;
    D3DTexture_WriteLevel(texture, 0, &desc);
    int32_t result = D3DXCreateTextureFromFileInMemoryEx(device, data, size, desc.width, desc.height, 1, 0, desc.format, 0,
                                                 kFilterLinear, kDefault, 0, nullptr, nullptr, &scratch);
    if (result >= 0)
    {
        void* source = nullptr;
        void* dest = nullptr;
        uint32_t sourceLayout[3] = {};
        uint32_t destLayout[3] = {};
        D3DTexture_LockLevel(scratch, 0, 0, 0, &source, &sourceLayout[0], &sourceLayout[1], &sourceLayout[2]);
        D3DTexture_LockLevel(texture, 0, 0, 0, &dest, &destLayout[0], &destLayout[1], &destLayout[2]);
        result = XGCopySurface(dest, desc.rowPitch, desc.width, desc.height, desc.format, nullptr, source,
                                             desc.rowPitch, desc.format, nullptr, 0, 1.0f);
        D3DResource_Unlock(texture, texture->baseAddressWord & ~0xFFFu, texture->mipAddressWord & ~0xFFFu);
        D3DResource_Unlock(scratch, scratch->baseAddressWord & ~0xFFFu, scratch->mipAddressWord & ~0xFFFu);
        Resource_UnbindAndRelease(&scratch);
    }
    g_xmemAllocHook = nullptr;
    g_xmemFreeHook = nullptr;
    return result;
}
