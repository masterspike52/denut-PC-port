#include "game/display.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

#include "core/math.h"
#include "game/camera.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/game_globals.h"
#include "game/game_main.h"
#include "game/global_shaders.h"
#include "game/graphics_quality.h"
#include "game/loading_screen.h"
#include "game/post_process.h"
#include "game/render_frame.h"
#include "game/tone_mapping.h"
#include "game/transitions.h"
#include "libraries/d3d.h"
#include "platform/platform.h"
#include "platform/window.h"

D3DDevice* g_device;              // 0x82E19AC8
D3DDevice* g_commandBufferDevice; // 0x82E19ACC
D3DTexture* g_frontBuffers[2];    // 0x82E0BC90
D3DSurface* g_tileColourTarget;   // 0x82E0BC98
D3DSurface* dword_82E0BC9C;
D3DSurface* g_screenColourTarget;             // 0x82E0BCA0
D3DSurface* g_halfScreenColourTarget;         // 0x82E0BCA4
D3DSurface* g_tileDepthTarget;                // 0x82E0BCA8
D3DSurface* g_screenDepthTarget;              // 0x82E0BCAC
uint32_t g_frontBufferIndex;                  // 0x82E0BCB0
D3DRect g_screenTiles[4];                     // 0x82E0BCB4
uint32_t g_tileWidth;                         // 0x82E0BD34
uint32_t g_tileHeight;                        // 0x82E0BD38
RenderCallbackSlot g_viewportCallbacks[2][2]; // 0x82E0BC70
int32_t g_changesScreenSaver;                 // 0x82E0BD3C
int32_t g_drawsBloom;                         // 0x82E0BD40
uint32_t g_clearColour;                       // 0x82E0BD44
DisplaySettings g_displaySettings;
int32_t g_displayModePending;  // 0x82E0BD84
int32_t g_usesReversedDepth;   // 0x82E0BD8C
int32_t g_splitIsStacked;      // 0x82E0BD90
int32_t g_wantsStackedSplit;   // 0x82E0BD94
int32_t g_clearsBeforePresent; // 0x82E0BD98
int32_t g_presentFence;        // 0x82E0BD9C
uint32_t g_frameTileCount; // 0x82E0BDA0
SafeAreas g_safeAreas;     // 0x82E0BDB0
GammaRamp g_gammaRamp;

namespace
{
constexpr uint32_t kFrontBufferFormat = 0x28280106;
constexpr uint32_t kColorFormat = 0x18280186;
constexpr uint32_t kDepthFormat = 0x1A220197;
constexpr uint32_t kTextureType = 3; // D3DRTYPE_TEXTURE
constexpr uint32_t kDeviceTypeHal = 1;
constexpr uint32_t kDeviceTypeCommandBuffer = 2;
constexpr uint32_t kClearAll = 0x2F;
constexpr uint32_t kResolveClearFlags = 0x100;
constexpr uint32_t kEdramTileBytes = 0x1400;

// 0x822E1F58. A power curve, then contrast and brightness, clamped to 16 bits.
uint16_t GammaRampEntry(int32_t index, float gamma, float brightness, float contrast)
{
    constexpr float kScale = 65536.0f;
    const float curve = Math_PowFast(static_cast<float>(static_cast<double>(index) * (1.0 / 256.0)), 1.0f / gamma);
    double value = static_cast<double>(curve) * (contrast * kScale) + (brightness - 1.0f) * kScale;
    if (value < 0.0)
        value = 0.0;
    else if (value > 65535.0)
        value = 65535.0;
    return static_cast<uint16_t>(static_cast<int32_t>(value));
}

// Inlined: the screen's EDRAM tiles from the top, 80x16 pixels of 4 bytes each.
uint32_t ScreenEdramTiles()
{
    const uint32_t width = g_displaySettings.width;
    const uint32_t height = g_displaySettings.height;
    return ((height + 15) & ~15u) * ((width + 79) / 80 * 80) * 4 / kEdramTileBytes;
}

} // namespace

// 0x823BB980
void Display_BuildPresentParameters(const DisplaySettings* settings, D3DPresentParameters* parameters)
{
    std::memset(parameters, 0, sizeof(*parameters));
    Display_QueryVideoMode(1, nullptr, &parameters->backBufferWidth, &parameters->backBufferHeight, nullptr);
    parameters->disableAutoFrontBuffer = 1;
    parameters->flags = settings->unk2C ? 0 : 1;
    parameters->backBufferCount = 0;
    parameters->enableAutoDepthStencil = 0;
    parameters->swapEffect = 1;
    parameters->multiSampleType = 0;
    parameters->backBufferFormat = kFrontBufferFormat;
    parameters->autoDepthStencilFormat = kDepthFormat;
    parameters->presentationInterval = 2;
}

// 0x822E9C80. EDRAM tiles for a surface; formats 21, 32 and 37 take 8 bytes a pixel, 2x and 4x MSAA double a side.
uint32_t EdramTiles(uint32_t width, uint32_t height, uint32_t format, int32_t multiSample)
{
    const uint32_t texelFormat = format & 0x3F;
    const uint32_t bytes = texelFormat == 21 || texelFormat == 32 || texelFormat == 37 ? 8 : 4;
    if (multiSample >= 1)
        height *= 2;
    if (multiSample >= 2)
        width *= 2;
    return ((height + 15) & ~15u) * 80 * ((width + 79) / 80) * bytes / kEdramTileBytes;
}

namespace
{
void ReleaseSurface(D3DSurface*& surface)
{
    if (surface)
    {
        D3DResource_Release(surface);
        surface = nullptr;
    }
}

// The XMLoadColor of a 0xRRGGBBAA colour.
Vec4 LoadClearColor(uint32_t color)
{
    return {static_cast<float>(color >> 24) / 255.0f, static_cast<float>((color >> 16) & 0xFF) / 255.0f,
            static_cast<float>((color >> 8) & 0xFF) / 255.0f, static_cast<float>(color & 0xFF) / 255.0f};
}

// Inlined render state sets: bits 4-6 of depthStencil, flagged dirty.
void SetDepthFunction(D3DDevice* device, uint32_t value)
{
    device->depthStencil = (device->depthStencil & ~0x70u) | (value << 4);
    device->dirtyStates |= 0x800;
    device->dirtyStates |= 0x20000;
}

// The inlined GetViewport: the device's viewport, its position and size truncated.
D3DViewport DeviceViewport(const D3DDevice* device)
{
    D3DViewport viewport;
    viewport.x = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[0]));
    viewport.y = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[1]));
    viewport.width = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[2]));
    viewport.height = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[3]));
    viewport.minZ = device->viewport[4];
    viewport.maxZ = device->viewport[5];
    return viewport;
}

// The fetch constant dirty bit of a sampler.
uint64_t SamplerMask(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}
} // namespace

// 0x82249288. Resolves the frame into the current front buffer and swaps; a pending clear runs first.
void Display_PresentFrame()
{
    if (g_clearsBeforePresent)
    {
        const D3DViewport saved = DeviceViewport(g_device);
        D3DViewport full = {0, 0, g_displaySettings.width, g_displaySettings.height, saved.minZ, saved.maxZ};
        D3DDevice_SetViewport(g_device, &full);
        D3DDevice_Clear(g_device, 0, nullptr, 0xF, 0, 1.0f, 0, false);
        D3DDevice_SetViewport(g_device, &saved);
    }
    D3DDevice* device = g_device;
    const uint32_t fence = device->currentFence;
    device->frameFence = fence;
    D3DDevice_KickOff(device);
    g_presentFence = static_cast<int32_t>(fence);
    D3DDevice_SetViewport(g_device, reinterpret_cast<const D3DViewport*>(&g_mainCamera.viewportX));
    dword_82E1B6C8 = 0;
    D3DDevice_Resolve(g_device, 0, nullptr, g_frontBuffers[g_frontBufferIndex], nullptr, 0, 0, nullptr, 1.0f, 0,
                      nullptr);
    g_usesReversedDepth = 0;
    SetDepthFunction(g_device, 3);
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 0, 0);
    D3DDevice_SynchronizeToPresentationInterval(g_device, 0);
    D3DDevice_Swap(g_device, g_frontBuffers[g_frontBufferIndex], nullptr);
    const int32_t changed = g_wantsStackedSplit - g_splitIsStacked;
    g_frontBufferIndex ^= 1;
    g_clearsBeforePresent = changed != 0;
    g_splitIsStacked = g_wantsStackedSplit;
    if (changed)
        CameraSystem_LayoutSplitScreen();
    Game_ProcessPendingReset(1);
}

// 0x82248170. Modes 0 and 3 set bits 4-6 of depthStencil to 7, 1 and 2 to 6 or 3 by g_usesReversedDepth; 1 and 3 set
// bit 2.
void Render_SetDepthMode(int32_t mode, D3DDevice* device)
{
    if (static_cast<uint32_t>(mode) > 3)
        return;
    const uint32_t depthFunction = mode == 0 || mode == 3 ? 7 : (g_usesReversedDepth ? 6 : 3);
    device->depthStencil = (device->depthStencil & ~0x70u) | (depthFunction << 4);
    device->dirtyStates |= 0x20800;
    if (mode == 1 || mode == 3)
        device->depthStencil |= 4;
    else
        device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
}

// 0x821FE498. Unbinds samplers 0 to 19; 0 to 15 also get bits 23-24 of their fetch word 3 set to 1 and filters 1.
void Device_UnbindTextures(D3DDevice* device)
{
    for (uint32_t sampler = 0; sampler < 16; ++sampler)
    {
        const uint64_t mask = SamplerMask(sampler);
        D3DDevice_SetTexture(device, sampler, nullptr, mask);
        D3DDevice_SetSamplerMaxMipLevel(device, sampler, 0);
        uint32_t& fetch = device->fetchConstants[sampler][3];
        fetch = (fetch & ~0x01800000u) | 0x00800000u;
        device->dirtyFetchConstants |= mask;
        D3DDevice_SetSamplerMinFilter(device, sampler, 1);
        D3DDevice_SetSamplerMagFilter(device, sampler, 1);
    }
    for (uint32_t sampler = 16; sampler < 20; ++sampler)
        D3DDevice_SetTexture(device, sampler, nullptr, SamplerMask(sampler));
}

// The XDK's inline IDirect3DResource9::IsSet: whether the device has the resource bound. The Xbox only looks where
// the type in its first word can be; the renderer's resources have no type there, so all places are looked at.
bool D3DResource_IsSet(const void* resource, const D3DDevice* device)
{
    for (const void* stream : device->streamSources)
    {
        if (stream == resource)
            return true;
    }
    for (const void* texture : device->boundTextures)
    {
        if (texture == resource)
            return true;
    }
    return device->indexBuffer == resource || device->renderTarget == resource || device->depthStencilSurface == resource ||
           device->vertexDeclaration == resource || device->vertexShader == resource || device->pixelShader == resource;
}

// 0x822E0C38. Whatever kind of resource is still bound, the Xbox only unbinds the textures before releasing it.
void Resource_UnbindAndRelease(D3DTexture** texture)
{
    D3DDevice* device = g_device;
    if (D3DResource_IsSet(*texture, device))
        Device_UnbindTextures(device);

    D3DResource_Release(*texture);
    *texture = nullptr;
}

// 0x822E0D78. Whatever kind of resource is still bound, the Xbox only unsets the vertex shader before releasing it.
void Resource_UnbindVertexShaderAndRelease(D3DVertexShader** shader)
{
    if (D3DResource_IsSet(*shader, g_device))
        D3DDevice_SetVertexShader(g_device, nullptr);
    D3DResource_Release(*shader);
    *shader = nullptr;
}

// 0x822E0EB8. Whatever kind of resource is still bound, the Xbox only unsets the vertex declaration before
// releasing it.
void Resource_UnbindVertexDeclAndRelease(D3DVertexDeclaration** declaration)
{
    D3DDevice* const device = g_device;
    if (D3DResource_IsSet(*declaration, device))
    {
        device->vertexDeclaration = nullptr;
        device->dirtyStates |= 0x80000;
    }
    D3DResource_Release(*declaration);
    *declaration = nullptr;
}

// 0x822E1010. Whatever kind of resource is still bound, the Xbox only unsets the pixel shader before releasing it.
void Resource_UnbindPixelShaderAndRelease(D3DPixelShader** shader)
{
    if (D3DResource_IsSet(*shader, g_device))
        D3DDevice_SetPixelShader(g_device, nullptr);
    D3DResource_Release(*shader);
    *shader = nullptr;
}

// 0x821F9558. Puts the game's default render states back and unbinds textures, shaders and streams.
void Render_ResetDeviceState()
{
    D3DDevice* device = g_device;
    if (!g_loadingScreenReady)
        return;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    D3DDevice_SetAlphaBlendEnable(device, 1);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 5.0f / 255.0f;
    device->dirtyStates |= 0x8000000;
    device->alphaTest = (device->alphaTest & ~7u) | 4;
    device->dirtyStates |= 0x200;
    Render_SetDepthMode(1, device);
    Device_UnbindTextures(device);
    D3DDevice_SetVertexShader(device, nullptr);
    D3DDevice_SetPixelShader(device, nullptr);
    device->vertexDeclaration = 0;
    device->dirtyStates |= 0x80000;
    // Stream i's dirty bit is that of vertex fetch constant 95 - i, three to a fetch constant.
    for (uint32_t stream = 0; stream < 16; ++stream)
        D3DDevice_SetStreamSource(device, stream, nullptr, 0, 0, SamplerMask((95 - stream) / 3));
    D3DDevice_SetIndices(device, 0);
}

namespace
{
constexpr float kLeastUltrawideAspect = 2.2f; // 21:9 monitors have 2.33 to 2.4
constexpr float kMostUltrawideAspect = 2.4f;

uint32_t s_wantedLines = kLayoutHeight;
bool s_wantsUltrawide;
uint32_t s_multiSample; // the tile targets', of g_graphicsQuality's

uint32_t WidthOfAspect(float aspect)
{
    constexpr uint32_t kMultiple = 8; // so that the halves and quarters of it are whole too
    return static_cast<uint32_t>(static_cast<float>(s_wantedLines) * aspect / kMultiple + 0.5f) * kMultiple;
}

uint32_t WantedWindowWidth()
{
    if (!s_wantsUltrawide)
        return s_wantedLines * 16 / 9;
    const float monitor = platform::MonitorAspect();
    return WidthOfAspect(monitor < kLeastUltrawideAspect ? 64.0f / 27.0f : std::min(monitor, kMostUltrawideAspect));
}

// The width that gives the picture the shape of the window's inside. A minimized window changes nothing.
uint32_t WantedWidth()
{
    constexpr float kSameShape = 0.005f;
    constexpr float kLeastAspect = 16.0f / 9.0f; // the menus need as much
    uint32_t width = 0;
    uint32_t height = 0;
    platform::GameWindowSize(&width, &height);
    if (!width || !height)
        return WantedWindowWidth();
    const float aspect =
        std::clamp(static_cast<float>(width) / static_cast<float>(height), kLeastAspect, kMostUltrawideAspect);
    for (const uint32_t exact : {WantedWindowWidth(), s_wantedLines * 16 / 9})
    {
        const float other = static_cast<float>(exact) / static_cast<float>(s_wantedLines);
        if (std::fabs(aspect / other - 1.0f) < kSameShape)
            return exact;
    }
    return WidthOfAspect(aspect);
}

// The targets that are as large as the picture, and the textures behind them. What had been drawn is lost.
void CreateSizedTargets(const DisplaySettings* settings)
{
    if (g_frontBuffers[0])
        Resource_UnbindAndRelease(&g_frontBuffers[0]);
    if (g_frontBuffers[1])
        Resource_UnbindAndRelease(&g_frontBuffers[1]);
    ReleaseSurface(g_screenColourTarget);
    ReleaseSurface(g_halfScreenColourTarget); // the Xbox leaves this one
    ReleaseSurface(g_tileColourTarget);
    ReleaseSurface(dword_82E0BC9C);
    ReleaseSurface(g_tileDepthTarget);
    ReleaseSurface(g_screenDepthTarget);

    // Each tile is a 64-aligned share of the Xbox's 720 lines, as the shaders know where they meet; the last takes
    // what's left.
    constexpr uint32_t kXboxHeight = 720;
    const uint32_t tileCount = Display_GetTileCount();
    if (static_cast<int32_t>(tileCount) > 1)
    {
        const uint32_t tileHeight = ((kXboxHeight / tileCount + 63) & ~63u) * settings->height / kXboxHeight;
        uint32_t tallest = 0;
        uint32_t top = 0;
        for (uint32_t i = 0; i < tileCount; ++i)
        {
            const uint32_t height = i == tileCount - 1 ? settings->height - top : tileHeight;
            if (height > tallest)
                tallest = height;
            g_screenTiles[i] = {0, static_cast<int32_t>(top), static_cast<int32_t>(settings->width),
                               static_cast<int32_t>(top + height)};
            top += height;
        }
        g_tileHeight = (tallest + 31) & ~31u;
        g_tileWidth = (static_cast<uint32_t>(g_screenTiles[0].x2) + 31) & ~31u;
    }
    else
    {
        g_tileWidth = settings->width;
        g_tileHeight = settings->height;
    }

    g_frontBuffers[0] = D3DDevice_CreateTexture(settings->width, settings->height, 1, 1, 0, kFrontBufferFormat, 0,
                                                kTextureType);
    g_frontBuffers[1] = D3DDevice_CreateTexture(settings->width, settings->height, 1, 1, 0, kFrontBufferFormat, 0,
                                                kTextureType);

    // The colour target sits in EDRAM after the depth target's tiles. The Xbox takes Display_GetMultisampleType's
    // samples, which are the graphics options' default.
    s_multiSample = g_graphicsQuality.multiSample;
    D3DSurfaceParameters surface = {};
    surface.base = EdramTiles(g_tileWidth, g_tileHeight, kDepthFormat, static_cast<int32_t>(s_multiSample));
    g_tileColourTarget = D3DDevice_CreateSurface(g_tileWidth, g_tileHeight, kColorFormat, s_multiSample, &surface);
    surface.base = ScreenEdramTiles();
    surface.hierarchicalZBase = 0;
    surface.colorExpBias = 0;
    g_screenColourTarget =
        D3DDevice_CreateSurface(g_displaySettings.width, g_displaySettings.height, kColorFormat, 0, &surface);
    g_halfScreenColourTarget = D3DDevice_CreateSurface(static_cast<int32_t>(g_displaySettings.width) / 2,
                                             static_cast<int32_t>(g_displaySettings.height) / 2, kColorFormat, 2,
                                             &surface);

    D3DDevice_SetRenderTarget(g_device, 0, g_screenColourTarget);
    D3DDevice_Clear(g_device, 0, nullptr, kClearAll, 0, 1.0f, 0, false);
    D3DDevice_Resolve(g_device, 0, nullptr, g_frontBuffers[0], nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
    D3DDevice_Resolve(g_device, kResolveClearFlags, nullptr, g_frontBuffers[1], nullptr, 0, 0, nullptr, 0.0f,
                      0, nullptr);

    surface.base = 0;
    surface.hierarchicalZBase = 0;
    g_tileDepthTarget = D3DDevice_CreateSurface(g_tileWidth, g_tileHeight, kDepthFormat, s_multiSample, &surface);
    surface.base = 0;
    surface.hierarchicalZBase = 0;
    g_screenDepthTarget =
        D3DDevice_CreateSurface(g_displaySettings.width, g_displaySettings.height, kDepthFormat, 0, &surface);
    g_frontBufferIndex = 0;

    PostProcess_CreateBuffers();
    ToneMapping_CreateTargets();
}

// The cameras in use and what was worked out from the one that's current. Others get their size when they're added.
void FitCameras()
{
    g_mainCamera.viewportX = 0;
    g_mainCamera.viewportY = 0;
    g_mainCamera.width = g_displaySettings.width;
    g_mainCamera.height = g_displaySettings.height;
    std::vector<std::pair<Camera*, float>> focalLengths; // the layout gives them all the usual one
    for (const auto& list : g_viewportCameraLists)
    {
        for (Camera* camera = list.first; camera; camera = camera->next)
            focalLengths.emplace_back(camera, camera->focalLength);
    }
    CameraSystem_LayoutSplitScreen();
    for (const auto& [camera, focalLength] : focalLengths)
        camera->focalLength = focalLength;
    g_viewportIsStale = 1;
    g_projectionIsStale = 1;
    g_viewIsStale = 1;
    g_hasPixelProjection = 0;
    dword_82E1B6C8 = 1;
}

void ChangeSize(uint32_t width, uint32_t height)
{
    D3DDevice_BlockUntilIdle(g_device);
    RenderTargets_WaitForWorkers();
    Device_UnbindTextures(g_device);
    D3DDevice_SetDepthStencilSurface(g_device, nullptr); // or it would be the one that's about to go
    g_displaySettings.width = width;
    g_displaySettings.height = height;
    CreateSizedTargets(&g_displaySettings);
    D3DDevice_SetDepthStencilSurface(g_device, g_screenDepthTarget);
    g_device->frontBuffer = g_frontBuffers[0];
    Display_ComputeSafeAreas();
    Transitions_FitFrameTexture();
    FitCameras();
}

// Nothing may be drawing to the targets by itself, or be waiting to come out of a loading screen.
bool CanChangeSize()
{
    return g_loadingScreenReady && g_mainThreadOwnsDevice && !Game_IsLoading() && Transitions_IsIdle() &&
           !g_frameCountdown;
}
} // namespace

void Display_FollowWindow()
{
    constexpr float kSettleTime = 0.15f; // while the window is being dragged
    static uint32_t s_comingWidth = 0;
    static uint32_t s_comingHeight = 0;
    static int64_t s_comingSince = 0;
    uint32_t windowWidth = 0;
    uint32_t windowHeight = 0;
    platform::GameWindowSize(&windowWidth, &windowHeight);
    if (!windowWidth || !windowHeight)
        return;
    const uint32_t width = WantedWidth();
    const uint32_t height = s_wantedLines;
    const int64_t now = platform::QueryCounter();
    if (width != s_comingWidth || height != s_comingHeight)
    {
        s_comingWidth = width;
        s_comingHeight = height;
        s_comingSince = now;
    }
    const bool isSameSize = width == g_displaySettings.width && height == g_displaySettings.height;
    const auto waited = static_cast<float>(now - s_comingSince) / static_cast<float>(platform::QueryFrequency());
    if (!CanChangeSize() || (!isSameSize && waited < kSettleTime && platform::IsGameWindowDragged()))
        return;
    if (!isSameSize || s_multiSample != g_graphicsQuality.multiSample)
        ChangeSize(width, height);
    RenderTargets_FollowOptions();
}

void Display_FitTarget(D3DSurface** target, uint32_t format, uint32_t edramTile)
{
    if (*target)
    {
        D3DSurfaceDesc desc;
        D3DSurface_GetDesc(*target, &desc);
        if (desc.width == g_displaySettings.width && desc.height == g_displaySettings.height)
            return;
        D3DResource_Release(*target);
    }
    const D3DSurfaceParameters parameters{edramTile, 0, 0};
    *target = D3DDevice_CreateSurface(g_displaySettings.width, g_displaySettings.height, format, 0, &parameters);
}

float Layout_Width()
{
    return static_cast<float>(g_displaySettings.width) * static_cast<float>(kLayoutHeight) /
           static_cast<float>(g_displaySettings.height);
}

float Layout_PixelsPerUnit()
{
    return static_cast<float>(g_displaySettings.height) / static_cast<float>(kLayoutHeight);
}

float Layout_MenuCanvasLeft()
{
    return (Layout_Width() - static_cast<float>(kMenuCanvasWidth)) * 0.5f;
}

float Layout_CoveringScale()
{
    return std::max(static_cast<float>(g_displaySettings.width) / static_cast<float>(kMenuCanvasWidth),
                    Layout_PixelsPerUnit());
}

void Display_GetWindowSize(uint32_t* width, uint32_t* height)
{
    *width = WantedWindowWidth();
    *height = s_wantedLines;
}

void Display_SetWantedLines(uint32_t lines)
{
    s_wantedLines = lines;
}

void Display_SetWantedShape(bool isUltrawide)
{
    s_wantsUltrawide = isUltrawide;
}

bool Display_IsUltrawide()
{
    return g_displaySettings.width > g_displaySettings.height * 16 / 9;
}

// 0x823BB0B8
void Display_Init()
{
    std::memset(&g_displaySettings, 0, sizeof(g_displaySettings));
    Display_QueryVideoMode(0, &g_displaySettings.videoMode, &g_displaySettings.width, &g_displaySettings.height,
                           &g_displaySettings.hiDef);
    g_displaySettings.unk14 = 0x200000;
    g_displaySettings.unk20 = 2;
    g_displaySettings.unk18 = 0x8000;
    g_displaySettings.unk28 = 1;
    g_displaySettings.multisampleMode = 1;
    g_displaySettings.widensSafeArea = 1;
    g_displaySettings.unk1C = 1;
    g_isWidescreen = 1;
    g_displaySettings.unk2C = 1;
    Display_CreateRenderTargets(&g_displaySettings);
    g_displayModePending = 0;
    g_drawsBloom = 1;
    Display_ComputeSafeAreas();

    g_changesScreenSaver = 1;
    platform::EnableScreenSaver(false);
    g_changesScreenSaver = 0;

    std::memset(g_viewportCallbacks, 0, sizeof(g_viewportCallbacks));
    g_presentFence = -1;
    g_splitIsStacked = 0;
    g_wantsStackedSplit = 0;
    g_clearsBeforePresent = 0;
}

// 0x822E1FF8. Each channel's gamma is its own value times g_masterGamma.
void GammaRamp_Update()
{
    for (int32_t i = 0; i < 256; ++i)
    {
        g_gammaRamp.red[i] = GammaRampEntry(i, g_masterGamma * g_redGamma, g_displayBrightness, g_displayContrast);
        g_gammaRamp.green[i] = GammaRampEntry(i, g_greenGamma * g_masterGamma, g_displayBrightness, g_displayContrast);
        g_gammaRamp.blue[i] = GammaRampEntry(i, g_blueGamma * g_masterGamma, g_displayBrightness, g_displayContrast);
    }
    D3DDevice_SetGammaRamp(g_device, &g_gammaRamp);
}

// 0x823BB7C0. Source 1 reports the current settings; anything else asks the system, rendering at the wanted size.
void Display_QueryVideoMode(int32_t source, int32_t* videoMode, uint32_t* width, uint32_t* height, int32_t* hiDef)
{
    if (source != 1)
    {
        platform::VideoMode mode;
        platform::GetVideoMode(&mode);
        const int32_t current = mode.height == 1080 && mode.hiDef ? (mode.interlaced ? 3 : 4) : 2;
        if (videoMode)
            *videoMode = current;
        if (width)
            *width = mode.width;
        if (height)
            *height = mode.height;
        if (hiDef)
            *hiDef = mode.hiDef;
        if (current == 2 || current == 3 || current == 4 || current == 1)
        {
            *width = WantedWidth();
            *height = s_wantedLines;
        }
        return;
    }

    const int32_t current = g_displaySettings.videoMode;
    if (current == 1)
    {
        if (videoMode)
            *videoMode = 1;
        if (width)
            *width = 640;
        if (height)
            *height = 480;
        if (hiDef)
            *hiDef = 0;
        return;
    }
    if (current < 2 || current > 4)
    {
        if (videoMode)
            *videoMode = 0;
        if (width)
            *width = 640;
        if (height)
            *height = 480;
        if (hiDef)
            *hiDef = 0;
        return;
    }
    if (videoMode)
        *videoMode = current;
    if (width)
        *width = g_displaySettings.width;
    if (height)
        *height = g_displaySettings.height;
    if (hiDef)
        *hiDef = g_displaySettings.hiDef;
}

// 0x821F99C0
uint32_t Display_GetTileCount()
{
    const uint32_t mode = g_displaySettings.multisampleMode;
    if (mode == 1)
        return 2;
    if (mode == 2)
        return g_displaySettings.videoMode >= 2 && g_displaySettings.videoMode <= 4 ? 4 : 2;
    return 1;
}

// 0x823BB1D8
int32_t Display_GetMultisampleType()
{
    if (g_displaySettings.multisampleMode == 1)
        return g_displaySettings.videoMode == 0 ? 2 : 1;
    if (g_displaySettings.multisampleMode == 2)
        return 2;
    return 0;
}

// 0x823BB220
void Display_CreateRenderTargets(DisplaySettings* settings)
{
    D3DPresentParameters parameters;
    Display_BuildPresentParameters(settings, &parameters);
    if (g_device)
    {
        D3DDevice_BlockUntilIdle(g_device);
        D3DDevice_Release(g_device);
    }
    Direct3D_CreateDevice(0, kDeviceTypeHal, nullptr, 1, &parameters, &g_device);
    if (g_commandBufferDevice)
    {
        D3DDevice_BlockUntilIdle(g_commandBufferDevice);
        D3DDevice_Release(g_commandBufferDevice);
    }
    Direct3D_CreateDevice(0, kDeviceTypeCommandBuffer, nullptr, 0, nullptr, &g_commandBufferDevice);
    CreateSizedTargets(settings);
    Display_SetPresentPreset(7);
    ToneMapping_Init();
}

// 0x823BBF50
void Display_ComputeSafeAreas()
{
    SafeAreas& areas = g_safeAreas;
    const float width = Layout_Width();
    const float height = static_cast<float>(kLayoutHeight);

    areas.height85 = height * 0.85f;
    areas.width85 = width * (g_displaySettings.widensSafeArea ? 0.93f : 0.85f);
    areas.height90 = height * 0.9f;
    areas.height90Copy = areas.height90;
    areas.width90 = width * 0.9f;
    areas.width90Copy = areas.width90;
    areas.height80 = height * 0.8f;
    areas.width80 = width * 0.8f;

    areas.top90 = (height - areas.height90) * 0.5f;
    areas.left90 = (width - areas.width90) * 0.5f;
    areas.centerY90 = areas.height90 * 0.5f + areas.top90;
    areas.centerX90 = areas.width90 * 0.5f + areas.left90;
    areas.centerX90Copy = areas.centerX90;
    areas.height90Inset = areas.height90 - 25.0f;
    areas.centerY90Copy = areas.centerY90;
    areas.width90Inset = areas.width90 - 25.0f;
    areas.left90Inset = areas.left90 + 12.5f;
    areas.top90Inset = areas.top90 + 12.5f;
    areas.bottom90 = height - (height - areas.height90) * 0.5f;
    areas.right90 = width - (width - areas.width90) * 0.5f;
    areas.bottom90Inset = areas.bottom90 - 12.5f;
    areas.right90Inset = areas.right90 - 12.5f;

    areas.left80 = (width - areas.width80) * 0.5f;
    areas.top80 = (height - areas.height80) * 0.5f;
    areas.centerX80 = areas.width80 * 0.5f + areas.left80;
    areas.centerY80 = areas.height80 * 0.5f + areas.top80;
    areas.bottom80 = height - (height - areas.height80) * 0.5f;
    areas.right80 = width - (width - areas.width80) * 0.5f;
}

// 0x823BBE58. Sets bits 23-29 of the device's blendEnable and its presentationInterval, one pair per preset.
void Display_SetPresentPreset(int32_t preset)
{
    struct Preset
    {
        uint32_t presentImmediateThreshold;
        uint32_t presentationInterval;
    };
    // 0x823BBE80 and the code after it are the Xbox's switch cases.
    static constexpr Preset kPresets[] = {
        {100, 0x80000000}, {0, 1}, {0, 2}, {0, 4}, {5, 2}, {10, 2}, {15, 2}, {20, 2}, {25, 2}, {30, 2},
    };
    D3DDevice* device = g_device;
    device->blendEnable = (device->blendEnable & ~0x3F800000u) | (kPresets[preset].presentImmediateThreshold << 23);
    device->presentationInterval = kPresets[preset].presentationInterval;
}

// 0x82246AF0. Points the device at the frame's targets and viewport; tiled frames go through the tile setup.
void Display_BeginFrame(uint32_t clearFlags)
{
    const Vec4 clearColor = LoadClearColor(g_clearColour);
    dword_82E1B6C8 = 1;
    Viewport_ApplyAspect();
    D3DDevice* device = g_device;
    device->frameFence = device->currentFence;
    D3DDevice_KickOff(device);

    D3DViewport viewport;
    g_frameTileCount = Display_GetTileCount();
    if (g_frameTileCount > 1)
    {
        D3DDevice_SetRenderTarget(g_device, 0, g_tileColourTarget);
        D3DDevice_SetDepthStencilSurface(g_device, g_tileDepthTarget);
        D3DDevice_BeginTiling(g_device, g_frameTileCount, g_screenTiles, &clearColor);
        D3DDevice_SetPredication(g_device, 0);
        Render_SetDepthMode(1, g_device);
    }
    else
    {
        if (Display_GetMultisampleType())
        {
            D3DDevice_SetRenderTarget(g_device, 0, g_tileColourTarget);
            D3DDevice_SetDepthStencilSurface(g_device, g_tileDepthTarget);
        }
        else
        {
            D3DDevice_SetRenderTarget(g_device, 0, g_screenColourTarget);
            D3DDevice_SetDepthStencilSurface(g_device, g_screenDepthTarget);
        }
        if (clearFlags)
            D3DDevice_Clear(g_device, 0, nullptr, clearFlags, std::rotr(g_clearColour, 8), 0.0f, 0, false);
    }

    viewport.x = 0;
    viewport.y = 0;
    viewport.width = g_displaySettings.width;
    viewport.height = g_displaySettings.height;
    viewport.minZ = 1.0f;
    viewport.maxZ = 0.0f;
    D3DDevice_SetViewport(g_device, &viewport);
    SetDepthFunction(g_device, 6);
    g_usesReversedDepth = 1;
}

// 0x82248A68. Resolves the frame into g_depthTexture and g_screenTexture, then puts back the camera's viewport.
void Display_ResolveSceneTextures()
{
    const Vec4 zero = {};
    // The main camera's viewport fields start at its viewportX.
    D3DDevice_SetViewport(g_device, reinterpret_cast<const D3DViewport*>(&g_mainCamera.viewportX));
    dword_82E1B6C8 = 0;
    if (g_frameTileCount > 1)
    {
        // Port only: just the fog reads the depth's words, before anything else.
        D3DDevice_Resolve(g_device, 0x14 | kResolveBriefWords, nullptr, &g_depthTexture, nullptr, 0, 0, nullptr, 1.0f,
                          0, nullptr);
        D3DDevice_EndTiling(g_device, &g_screenTexture, &zero);
        SetDepthFunction(g_device, 3);
        D3DDevice_SetRenderTarget(g_device, 0, g_screenColourTarget);
        D3DDevice_SetDepthStencilSurface(g_device, g_screenDepthTarget);
        D3DDevice_DiscardTargets(g_device, 0x31); // port only: the scene is drawn over all of them next
    }
    else
    {
        D3DDevice_Resolve(g_device, 0x14, nullptr, &g_depthTexture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
        D3DDevice_Resolve(g_device, 0, nullptr, &g_screenTexture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
    }
    D3DDevice* device = g_device;
    device->frameFence = device->currentFence;
    D3DDevice_KickOff(device);
    Game_ProcessPendingReset(1);
}

// 0x821D53E8. Render state sets: viewportTransform is 1087 when enablesViewport is set, else 1024, and bit 16 of
// clipping when it's clear.
void D3DDevice_SetViewportEnabled(D3DDevice* device, int32_t enablesViewport)
{
    device->viewportTransform = enablesViewport ? 1087 : 1024;
    device->clipping = (device->clipping & ~0x10000u) | (enablesViewport ? 0u : 0x10000u);
    device->dirtyStates |= 0x20;
    device->dirtyStates |= 0x80;
}

// 0x823BBA30. Draws g_screenTexture and g_depthTexture over the device's viewport as one triangle.
void Render_RestoreSceneColourAndDepth()
{
    D3DDevice* device = g_device;
    const uint32_t x = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[0]));
    const uint32_t y = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[1]));
    const uint32_t w = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[2]));
    const uint32_t h = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[3]));
    void* depth = device->depthStencilSurface;
    if (depth)
        D3DResource_AddRef(depth);
    D3DResource_Release(depth);

    const float width = static_cast<float>(static_cast<int32_t>(g_displaySettings.width));
    const float height = static_cast<float>(static_cast<int32_t>(g_displaySettings.height));
    const float u0 = static_cast<float>(x) / width;
    const float v0 = static_cast<float>(y) / height;
    const float u1 = static_cast<float>(x + w) / width;
    const float v1 = static_cast<float>(y + h) / height;
    const float u2 = (u1 - u0) + u1;
    const float v2 = (v1 - v0) + v1;

    D3DDevice_SetVertexShader(g_device, g_textureVertexShader);
    device = g_device;
    device->vertexDeclaration = g_position2TextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetPixelShader(g_device, g_textureAndDepthPixelShader);
    D3DDevice_SetAlphaBlendEnable(g_device, 0);

    device = g_device;
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    device->depthStencil |= 0x70;
    device->dirtyStates |= 0x20800;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset |= 1;
    device->dirtyMiscStates |= 1ull << 35;
    D3DDevice_SetTexture(g_device, 0, &g_screenTexture, 0x80000000);
    D3DDevice_SetTexture(g_device, 1, &g_depthTexture, 0x40000000);

    // The rows from 0x820011D0 and 0x82001180, transposed: positions 0 to 2 map to -1 to 3 across the screen.
    const float rows[4][4] = {
        {2.0f, 0.0f, 0.0f, 0.0f},
        {0.0f, -2.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, -0.005f, 0.0f},
        {-1.0f, 1.0f, 0.5f, 1.0f},
    };
    float constants[4][4];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            constants[i][j] = rows[j][i];
    D3DDevice_SetVertexShaderConstantF(g_device, 0, &constants[0][0], 4, 1ull << 63);

    float* vertices = static_cast<float*>(D3DDevice_BeginVertices(g_device, 4, 3, 16));
    if (vertices)
    {
        device = g_device;
        vertices[0] = 0.0f;
        vertices[1] = 0.0f;
        vertices[2] = u0;
        vertices[3] = v0;
        device->commandPosition = device->verticesEnd;
        vertices[4] = 2.0f;
        vertices[5] = 0.0f;
        vertices[6] = u2;
        vertices[7] = v0;
        vertices[8] = 0.0f;
        vertices[9] = 2.0f;
        vertices[10] = u0;
        vertices[11] = v2;
    }

    device = g_device;
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= 1ull << 35;
    SetDepthFunction(device, 6);
}

// 0x822E0430. Draws one triangle over a width x height target, with UVs from uvMin to uvMax across it.
void Render_DrawFullscreenTriangle(uint32_t width, uint32_t height, const float* uvMin, const float* uvMax,
                                   D3DDevice* device)
{
    const float w = static_cast<float>(static_cast<int64_t>(static_cast<int32_t>(width)));
    const float h = static_cast<float>(static_cast<int64_t>(static_cast<int32_t>(height)));
    const float u2 = (uvMax[0] - uvMin[0]) + uvMax[0];
    const float v2 = (uvMax[1] - uvMin[1]) + uvMax[1];

    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    device->depthEnabled = 0;
    device->depthStencil &= ~2u;
    device->dirtyStates |= 0x20800;
    device->halfPixelOffset |= 1;
    device->dirtyMiscStates |= 1ull << 35;
    device->vertexDeclaration = g_position2ColourTextureDecl;
    device->dirtyStates |= 0x80000;

    // Pixel positions map to clip space, transposed into four constant registers.
    const float invW = 1.0f / w;
    const float invH = 1.0f / -h;
    const float rows[4][4] = {
        {invW * 2.0f, 0.0f, 0.0f, 0.0f},
        {0.0f, invH * 2.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, -0.005f, 0.0f},
        {-(invW * w), -(h * invH), 0.5f, 1.0f},
    };
    float constants[4][4];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            constants[i][j] = rows[j][i];
    D3DDevice_SetVertexShaderConstantF(device, 0, &constants[0][0], 4, 1ull << 63);

    // Three vertices of x, y, colour, u, v.
    auto* vertices = static_cast<uint32_t*>(D3DDevice_BeginVertices(device, 4, 3, 20));
    if (vertices)
    {
        const auto put = [&](int index, float x, float y, float u, float v) {
            uint32_t* vertex = vertices + index * 5;
            std::memcpy(&vertex[0], &x, 4);
            std::memcpy(&vertex[1], &y, 4);
            vertex[2] = 0xFFFFFFFF;
            std::memcpy(&vertex[3], &u, 4);
            std::memcpy(&vertex[4], &v, 4);
        };
        put(0, 0.0f, 0.0f, uvMin[0], uvMin[1]);
        put(1, w * 2.0f, 0.0f, u2, uvMin[1]);
        put(2, 0.0f, h * 2.0f, uvMin[0], v2);
        device->commandPosition = device->verticesEnd;
    }

    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= 1ull << 35;
}

// 0x822E03E0
void Render_DrawFullscreenTriangleUnitUV(uint32_t width, uint32_t height, D3DDevice* device)
{
    const float uvMin[2] = {0.0f, 0.0f};
    const float uvMax[2] = {1.0f, 1.0f};
    Render_DrawFullscreenTriangle(width, height, uvMin, uvMax, device);
}

// 0x822E0AF0
void Render_DrawFullscreenTexture(D3DTexture* texture)
{
    const float uvMin[2] = {0.0f, 0.0f};
    const float uvMax[2] = {1.0f, 1.0f};
    D3DDevice_SetVertexShader(g_device, g_textureVertexShader);
    D3DDevice_SetPixelShader(g_device, g_texturePixelShader);
    D3DDevice_SetTexture(g_device, 0, texture, 0x80000000);
    Render_DrawFullscreenTriangle(g_displaySettings.width, g_displaySettings.height, uvMin, uvMax, g_device);
}

// 0x822E8C10. Draws a quad over the rect x0, y0 to x1, y1 in layout units with UVs 0 to 1, v down from y1.
void Render_DrawLayoutQuad(float x0, float y0, float x1, float y1)
{
    D3DDevice* device = g_device;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset |= 1;
    device->dirtyMiscStates |= 1ull << 35;

    // Positions map to clip space, through the identity and transposed into four constant registers.
    const float w = Layout_Width();
    const float h = static_cast<float>(kLayoutHeight);
    const float invH = 1.0f / -h;
    const float invW = 1.0f / w;
    const Matrix44 rows{{{invW * 2.0f, 0.0f, 0.0f, 0.0f},
                         {0.0f, invH * 2.0f, 0.0f, 0.0f},
                         {0.0f, 0.0f, -0.005f, 0.0f},
                         {-(invW * w), -(invH * h), 0.5f, 1.0f}}};
    const Matrix44 m = Matrix44_Transpose(Matrix44_Multiply(g_identityMatrix, rows));
    D3DDevice_SetVertexShaderConstantF(device, 0, &m.r[0].x, 4, 1ull << 63);

    // Four vertices of x, y, colour, u, v.
    uint32_t vertices[4][5];
    const auto put = [&](int index, float x, float y, float u, float v) {
        std::memcpy(&vertices[index][0], &x, 4);
        std::memcpy(&vertices[index][1], &y, 4);
        vertices[index][2] = 0xFFFFFFFF;
        std::memcpy(&vertices[index][3], &u, 4);
        std::memcpy(&vertices[index][4], &v, 4);
    };
    put(0, x0, y1, 0.0f, 1.0f);
    put(1, x1, y1, 1.0f, 1.0f);
    put(2, x1, y0, 1.0f, 0.0f);
    put(3, x0, y0, 0.0f, 0.0f);
    D3DDevice_DrawVerticesUP(g_device, 13, 4, vertices, 20);

    device = g_device;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= 1ull << 35;
}

// 0x822E9190. Draws texture over rect; the constant at 0x800 takes the depth of distance through projection.
void Render_DrawTextureAtDepth(const int32_t* rect, D3DTexture* texture, const Matrix44& projection,
                                        float distance)
{
    const Vec4 v{0.0f, 0.0f, distance, -1.0f};
    const Vec4 p{v.x * projection.r[0].x + v.y * projection.r[1].x + v.z * projection.r[2].x + v.w * projection.r[3].x,
                 v.x * projection.r[0].y + v.y * projection.r[1].y + v.z * projection.r[2].y + v.w * projection.r[3].y,
                 v.x * projection.r[0].z + v.y * projection.r[1].z + v.z * projection.r[2].z + v.w * projection.r[3].z,
                 v.x * projection.r[0].w + v.y * projection.r[1].w + v.z * projection.r[2].w + v.w * projection.r[3].w};
    const float depth = p.z / p.w;

    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    D3DDevice* device = g_device;
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 5.0f / 255.0f;
    device->dirtyStates |= 0x8000000;
    D3DDevice_SetTexture(g_device, 0, texture, 0x80000000);
    device = g_device;
    device->fetchConstants[0][3] = (device->fetchConstants[0][3] & ~0x01800000u) | 0x00800000u;
    device->dirtyFetchConstants |= 0x80000000ull;
    D3DDevice_SetSamplerMinFilter(g_device, 0, 1);
    D3DDevice_SetSamplerMagFilter(g_device, 0, 1);
    device = g_device;
    device->fetchConstants[0][0] = (device->fetchConstants[0][0] & ~0x1C00u) | 0x0800u;
    device->dirtyFetchConstants |= 0x80000000ull;
    device->fetchConstants[0][0] = (device->fetchConstants[0][0] & ~0xE000u) | 0x4000u;
    device->dirtyFetchConstants |= 0x80000000ull;
    device->vertexDeclaration = g_position2ColourTextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, g_textureZOverrideVertexShader);
    D3DDevice_SetPixelShader(g_device, g_texturePixelShader);

    device = g_device;
    device->vertexConstant8[0] = depth;
    device->vertexConstant8[1] = p.y;
    device->vertexConstant8[2] = p.z;
    device->vertexConstant8[3] = p.w;
    device->dirtyVertexConstants |= 1ull << 61;

    // The same states are set before and after the draw.
    const auto setStates = [] {
        D3DDevice* const d = g_device;
        d->depthEnabled = 1;
        d->depthStencil = (d->depthStencil & ~2u) | (d->depthStencilSurface ? 2u : 0u);
        d->dirtyStates |= 0x20800;
        d->depthStencil |= 4;
        d->dirtyStates |= 0x800;
    };
    setStates();
    Render_DrawLayoutQuad(static_cast<float>(rect[0]), static_cast<float>(rect[1]), static_cast<float>(rect[2]),
                       static_cast<float>(rect[3]));
    setStates();
}
