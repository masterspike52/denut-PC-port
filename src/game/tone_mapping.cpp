#include "game/tone_mapping.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include "game/display.h"
#include "game/global_shaders.h"
#include "game/post_process.h"
#include "libraries/d3d.h"

int32_t g_adaptsExposure;   // 0x82DF0860
float g_targetLuminance;    // 0x82DF0864
float g_luminanceAdaptRate; // 0x82DF0868
float g_luminancePower;     // 0x82DF086C
float g_neutralExposure;    // 0x82DF0870
float g_exposureStrength;   // 0x82DF0874
int32_t g_marksGlow; // 0x82DF0878
float g_glowThreshold;         // 0x82DF087C
float g_glowAmount;         // 0x82DF0880
int32_t g_usesToneShares;      // 0x82DF0884
float g_toneShares[10];        // 0x82DF0888
float g_adaptedLuminance;      // 0x82DF08B0
float g_toneRunningShares[10]; // 0x82DF08B4
int32_t g_toneTargetIndex;     // 0x82DF08DC
D3DTexture* g_toneTextures[2]; // 0x82DF08E0
D3DSurface* g_toneTargets[2];  // 0x82DF08E8
int32_t g_hasToneTargets;      // 0x82E18748

namespace
{
constexpr uint32_t kFormatA8R8G8B8 = 0x18280186;
constexpr uint32_t kTextureType = 3;
constexpr uint32_t kEdramTileSize = 0x1400; // one 80x16 tile of 32-bit pixels
constexpr int32_t kReducedShift = 4;
constexpr uint64_t kSampler0 = 1ull << 31;

// Sets the 3-bit fields at bits 10 and 13 of the sampler's fetch word 0, dirtying the sampler after each.
void SetSamplerAddressModes(D3DDevice* device, uint32_t sampler, uint32_t first, uint32_t second)
{
    const uint64_t dirty = (1ull << 63) >> (sampler + 32);
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~0x1C00u) | ((first & 7) << 10);
    device->dirtyFetchConstants |= dirty;
    fetch = (fetch & ~0xE000u) | ((second & 7) << 13);
    device->dirtyFetchConstants |= dirty;
}

// depthStencil's bit 1 follows depthEnabled only while depthStencilSurface is set.
void SetDepthTest(D3DDevice* device, uint32_t value)
{
    device->depthEnabled = value;
    device->depthStencil = (device->depthStencil & ~2u) | (((device->depthStencilSurface ? value : 0) & 1) << 1);
    device->dirtyStates |= 0x20800;
}

// Draws the bound texture over a width by height target, its coordinates inset half a texel at each edge.
void DrawInset(uint32_t width, uint32_t height)
{
    const float low[2] = {static_cast<float>(0.5 / static_cast<double>(width)),
                          static_cast<float>(0.5 / static_cast<double>(height))};
    const float high[2] = {1.0f - low[0], 1.0f - low[1]};
    Render_DrawFullscreenTriangle(width, height, low, high, g_device);
}

void ResolveInto(D3DTexture* texture, uint32_t width, uint32_t height)
{
    const D3DRect rect{0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)};
    D3DDevice_Resolve(g_device, 0, &rect, texture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
}

// The word at 0x82DF08B4 plus 4 * index on the Xbox, read as a float: the running shares, then the frame index and
// the low bits of the two target textures that follow them there.
float ShareWord(int32_t index)
{
    if (index < 10)
        return g_toneRunningShares[index];
    if (index == 10)
        return std::bit_cast<float>(g_toneTargetIndex);
    return std::bit_cast<float>(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_toneTextures[index - 11])));
}
} // namespace

// 0x822E8B58. The screen size divided by 2 to the power of shift + 1.
void ToneMapping_ReducedScreenSize(int32_t shift, int32_t* width, int32_t* height)
{
    const float scale = 1.0f / static_cast<float>(std::pow(2.0, static_cast<float>(shift + 1)));
    *width = static_cast<int32_t>(static_cast<float>(static_cast<int32_t>(g_displaySettings.width)) * scale);
    *height = static_cast<int32_t>(static_cast<float>(static_cast<int32_t>(g_displaySettings.height)) * scale);
}

// The first part of 0x822EB8A0: the two 1/64-screen targets, in EDRAM after two screens' worth of tiles.
void ToneMapping_CreateTargets()
{
    for (int i = 0; g_hasToneTargets && i < 2; ++i)
    {
        D3DResource_Release(g_toneTextures[i]);
        D3DResource_Release(g_toneTargets[i]);
    }
    g_hasToneTargets = 1;
    int32_t width = 0;
    int32_t height = 0;
    ToneMapping_ReducedScreenSize(kReducedShift, &width, &height);
    const uint32_t tiledHeight = (g_displaySettings.height + 15) & ~15u;
    const uint32_t tiledWidth = 80 * ((g_displaySettings.width + 79) / 80);
    const uint32_t screenTiles = tiledHeight * tiledWidth * 4 / kEdramTileSize;
    for (int i = 0; i < 2; ++i)
    {
        g_toneTextures[i] = D3DDevice_CreateTexture(width / 2, height / 2, 1, 1, 0, kFormatA8R8G8B8, 0, kTextureType);
        D3DSurfaceParameters parameters{}; // the Xbox leaves hierarchicalZBase unset
        parameters.base = screenTiles + screenTiles;
        g_toneTargets[i] = D3DDevice_CreateSurface(width / 2, height / 2, kFormatA8R8G8B8, 0, &parameters);
    }
}

// The rest of 0x822EB8A0.
void ToneMapping_Init()
{
    g_adaptsExposure = 0;
    g_marksGlow = 0;
    g_targetLuminance = 0.386f;
    g_neutralExposure = 1.0f;
    g_exposureStrength = 1.0f;
    g_usesToneShares = 0;
    g_luminanceAdaptRate = 0.1f;
    g_luminancePower = 1.0f;
    g_glowAmount = 1.0f;
    g_glowThreshold = 1.0f;
    for (float& value : g_toneShares)
        value = 0.5f;
    g_adaptedLuminance = 1.0f;
    g_toneTargetIndex = 0;
}

// 0x822EBC28. Downsamples the resolved screen to an eighth, a 16th and a 32nd of its size, then into this frame's
// 1/64-screen target, resolving each step. The Xbox sets only the viewport's size; the rest is stack left over.
void ToneMapping_DownsampleLuminance()
{
    D3DViewport viewport{};
    const auto eighthWidth =
        static_cast<uint32_t>(static_cast<float>(static_cast<int32_t>(g_displaySettings.width)) * 0.125f);
    const auto eighthHeight =
        static_cast<uint32_t>(static_cast<float>(static_cast<int32_t>(g_displaySettings.height)) * 0.125f);
    viewport.width = eighthWidth;
    viewport.height = eighthHeight;
    D3DDevice_SetViewport(g_device, &viewport);
    D3DDevice_SetRenderTarget(g_device, 0, g_downscaledTargets[2]);
    D3DDevice_SetPixelShader(g_device, g_downsamplePixelShader);
    D3DDevice_SetTexture(g_device, 0, &g_screenTexture, kSampler0);
    DrawInset(eighthWidth, eighthHeight);
    ResolveInto(&g_downscaledTextures[2], eighthWidth, eighthHeight);

    for (int32_t step = 0; step < 2; ++step)
    {
        int32_t width = 0;
        int32_t height = 0;
        ToneMapping_ReducedScreenSize(3 + step, &width, &height);
        viewport.width = static_cast<uint32_t>(width);
        viewport.height = static_cast<uint32_t>(height);
        D3DDevice_SetViewport(g_device, &viewport);
        D3DDevice_SetTexture(g_device, 0, &g_downscaledTextures[2 + step], kSampler0);
        D3DDevice_SetRenderTarget(g_device, 0, g_downscaledTargets[3 + step]);
        DrawInset(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
        ResolveInto(&g_downscaledTextures[3 + step], static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    }

    int32_t width = 0;
    int32_t height = 0;
    ToneMapping_ReducedScreenSize(kReducedShift, &width, &height);
    const auto finalWidth = static_cast<uint32_t>(width / 2);
    const auto finalHeight = static_cast<uint32_t>(height / 2);
    viewport.width = finalWidth;
    viewport.height = finalHeight;
    D3DSurface* const target = g_toneTargets[g_toneTargetIndex];
    D3DTexture* const texture = g_toneTextures[g_toneTargetIndex];
    D3DDevice_SetViewport(g_device, &viewport);
    D3DDevice_SetTexture(g_device, 0, &g_downscaledTextures[4], kSampler0);
    D3DDevice_SetRenderTarget(g_device, 0, target);
    DrawInset(finalWidth, finalHeight);
    ResolveInto(texture, finalWidth, finalHeight);
}

// 0x822EBFF8. Reads this frame's 1/64-screen texture back: the mean of each texel's brightest channel raised to
// g_luminancePower, taken back by its root, as a share of 255.
float ToneMapping_MeasureAverageLuminance()
{
    constexpr uint32_t kLockReadOnly = 16;
    float sum = 0.0f;
    D3DTexture* const texture = g_toneTextures[g_toneTargetIndex];
    void* data = nullptr;
    uint32_t pitch = 0;
    uint32_t unused[2] = {};
    D3DTexture_LockLevel(texture, 0, 0, kLockReadOnly, &data, &pitch, &unused[0], &unused[1]);
    int32_t width = 0;
    int32_t height = 0;
    ToneMapping_ReducedScreenSize(kReducedShift, &width, &height);
    const int32_t columns = width / 2;
    const int32_t rows = height / 2;
    const auto* const texels = static_cast<const uint32_t*>(data);
    for (int32_t x = 0; x < columns; ++x)
    {
        for (int32_t y = 0; y < rows; ++y)
        {
            const uint32_t texel = texels[XGAddress2DTiledOffset(static_cast<uint32_t>(x), static_cast<uint32_t>(y),
                                                                 pitch / 4, 4)]; // the Xbox gives it bytes, unused so low
            const uint32_t brightest = std::max({(texel >> 16) & 0xFF, (texel >> 8) & 0xFF, texel & 0xFF});
            sum += static_cast<float>(std::pow(static_cast<double>(static_cast<float>(brightest)),
                                               static_cast<double>(g_luminancePower)));
        }
    }
    D3DResource_Unlock(texture, texture->baseAddressWord & ~0xFFFu, texture->mipAddressWord & ~0xFFFu);
    const auto root =
        static_cast<float>(std::pow(static_cast<double>(sum), static_cast<double>(1.0f / g_luminancePower)));
    return root / static_cast<float>(columns * rows) * 0.0039215689f; // flt_82109874, 1 / 255
}

// 0x822EC190. Draws the resolved screen onto the screen target through the HDR and bloom shader, with the exposure
// and the curve's running shares as constants; while g_usesToneShares is set the shares are rebuilt first.
void ToneMapping_ApplyExposure(float exposure)
{
    D3DDevice_SetRenderTarget(g_device, 0, g_screenColourTarget);
    D3DDevice_SetPixelShader(g_device, g_hdrAndBloomFinalPixelShader);
    if (g_usesToneShares)
    {
        float total = 0.0f;
        for (int32_t i = 1; i < 10; ++i)
            total = g_toneShares[i] + total;
        g_toneRunningShares[0] = 0.0f;
        const float scale = 1.0f / total;
        for (int32_t i = 0; i < 9; ++i)
            g_toneRunningShares[i + 1] = g_toneShares[i + 1] * scale + g_toneRunningShares[i];
        g_toneRunningShares[9] = 1.0f;
    }
    D3DDevice_SetBoolConstants(g_device, 0, &g_adaptsExposure, 1);
    D3DDevice_SetBoolConstants(g_device, 1, &g_marksGlow, 1);
    D3DDevice_SetBoolConstants(g_device, 2, &g_usesToneShares, 1);

    // Pixel constant 0, then 1 to 10 four shares at a time from each in turn, and 11 the same as 10. Past the shares
    // the Xbox reads on into the frame index and the targets.
    D3DDevice* device = g_device;
    device->pixelConstant0[0] = exposure;
    device->pixelConstant0[1] = g_glowThreshold;
    device->pixelConstant0[2] = g_glowAmount;
    device->pixelConstant0[3] = 0.0f;
    device->dirtyPixelConstants |= 1ull << 63;
    float* const constants[11] = {device->pixelConstant1, device->pixelConstant2, device->pixelConstant3, device->pixelConstant4,
                                  device->pixelConstant5, device->pixelConstant6, device->pixelConstant7, device->pixelConstant8,
                                  device->pixelConstant9, device->pixelConstant10, device->pixelConstant11};
    for (int32_t i = 0; i < 10; ++i)
    {
        for (int32_t k = 0; k < 4; ++k)
            constants[i][k] = ShareWord(i + k);
        device->dirtyPixelConstants |= (1ull << 63) >> ((i + 1) / 4);
    }
    for (int32_t k = 0; k < 4; ++k)
        constants[10][k] = ShareWord(9 + k);
    device->dirtyPixelConstants |= 1ull << 61;

    D3DDevice_SetTexture(g_device, 0, &g_screenTexture, kSampler0);
    device = g_device;
    device->fetchConstants[0][3] &= ~0x01800000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetSamplerMinFilter(g_device, 0, 0);
    D3DDevice_SetSamplerMagFilter(g_device, 0, 0);
    Render_DrawFullscreenTriangleUnitUV(g_displaySettings.width, g_displaySettings.height, g_device);
}

// 0x822EBA18. With either tone mapping switch on, resolves the screen and draws it back exposed. While adapting, the
// luminance is read from the other frame's target, the one written a frame ago.
void ToneMapping_Render()
{
    if (!g_adaptsExposure && !g_marksGlow)
        return;
    float exposure = 1.0f;
    D3DDevice_SetVertexShader(g_device, g_textureVertexShader);
    SetSamplerAddressModes(g_device, 0, 2, 2);
    SetSamplerAddressModes(g_device, 1, 2, 2);
    D3DDevice_SetAlphaBlendEnable(g_device, 0);
    D3DDevice* device = g_device;
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    SetDepthTest(g_device, 0);
    device = g_device;
    device->halfPixelOffset |= 1;
    device->dirtyMiscStates |= 1ull << 35;
    D3DDevice_Resolve(g_device, 0, nullptr, &g_screenTexture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
    if (g_adaptsExposure)
    {
        ToneMapping_DownsampleLuminance();
        g_toneTargetIndex = (g_toneTargetIndex + 1) % 2;
        const float luminance = ToneMapping_MeasureAverageLuminance();
        g_adaptedLuminance = (luminance - g_adaptedLuminance) * g_luminanceAdaptRate + g_adaptedLuminance;
        exposure = (g_targetLuminance / g_adaptedLuminance - g_neutralExposure) * g_exposureStrength + g_neutralExposure;
    }
    ToneMapping_ApplyExposure(exposure);
}
