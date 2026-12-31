#include "game/depth_of_field.h"

#include <algorithm>
#include <cmath>

#include "game/camera.h"
#include "game/display.h"
#include "game/global_shaders.h"
#include "game/graphics_quality.h"
#include "game/post_process.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

namespace
{
constexpr uint32_t kFormatA8R8G8B8 = 0x18280186;
constexpr uint32_t kTriangleList = 4;
constexpr uint64_t kSampler0 = 1ull << 31;
constexpr uint64_t kSampler1 = 1ull << 30;
constexpr uint64_t kSampler2 = 1ull << 29;
constexpr uint64_t kSampler3 = 1ull << 28;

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

// The rows from 0x820011D0 and 0x82001180, transposed: positions 0 to 2 map to -1 to 3 across the screen.
void SetUnitToClip(D3DDevice* device)
{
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
    D3DDevice_SetVertexShaderConstantF(device, 0, &constants[0][0], 4, 1ull << 63);
}

uint32_t Truncate(float value)
{
    return static_cast<uint32_t>(static_cast<int64_t>(value));
}
} // namespace

// 0x822EA820. One triangle over the target with UVs uvMin at clip 0 and uvMax at clip 2.
void DepthOfField_DrawBlurTriangle(const float* uvMin, const float* uvMax, D3DDevice* device)
{
    SetUnitToClip(device);
    if (auto* const vertices = static_cast<float*>(D3DDevice_BeginVertices(device, kTriangleList, 3, 16)))
    {
        const float data[12] = {0.0f, 0.0f, uvMin[0], uvMin[1], 2.0f, 0.0f, uvMax[0], uvMin[1],
                                0.0f, 2.0f, uvMin[0], uvMax[1]};
        std::copy(data, data + 12, vertices);
        device->commandPosition = device->verticesEnd;
    }
}

// 0x822EA0B8
D3DTexture* DepthOfField_BlurScene(D3DTexture* out, D3DDevice* device, D3DTexture* scene, float* uvMin, float* uvMax)
{
    const uint32_t x = Truncate(device->viewport[0]);
    const uint32_t y = Truncate(device->viewport[1]);
    const uint32_t w = Truncate(device->viewport[2]);
    const uint32_t h = Truncate(device->viewport[3]);
    const D3DViewport saved{x, y, w, h, device->viewport[4], device->viewport[5]};
    D3DSurface* const target = device->renderTarget;
    if (target)
        D3DResource_AddRef(target);
    auto* const depth = static_cast<D3DSurface*>(device->depthStencilSurface);
    if (depth)
        D3DResource_AddRef(depth);
    D3DDevice_SetRenderTarget(device, 0, g_downscaledTargets[1]);
    D3DDevice_SetDepthStencilSurface(device, nullptr);
    D3DDevice_DiscardTargets(device, 1); // port only
    SetDepthTest(device, 0);
    D3DDevice_SetAlphaBlendEnable(device, 0);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= 1ull << 35;
    D3DDevice_SetTexture(device, 0, scene, kSampler0);
    device->fetchConstants[0][3] &= ~0x01800000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    SetSamplerAddressModes(device, 0, 2, 2);
    device->vertexDeclaration = g_position2TextureDecl;
    device->dirtyStates |= 0x80000;

    const float width = static_cast<float>(w);
    const float height = static_cast<float>(h);
    const uint32_t quarterWidth = Truncate(width * 0.25f);
    const uint32_t quarterHeight = Truncate(height * 0.25f);
    const D3DViewport quarter{0, 0, quarterWidth, quarterHeight, 0.0f, 1.0f};
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_quickBlurPixelShader);
    D3DDevice_SetViewport(device, &quarter);
    const float screenWidth = static_cast<float>(static_cast<int32_t>(g_displaySettings.width));
    const float screenHeight = static_cast<float>(static_cast<int32_t>(g_displaySettings.height));
    uvMin[0] = static_cast<float>(x) / screenWidth;
    uvMin[1] = static_cast<float>(y) / screenHeight;
    uvMax[0] = (width * 2.0f + static_cast<float>(x)) / screenWidth;
    uvMax[1] = (height * 2.0f + static_cast<float>(y)) / screenHeight;
    DepthOfField_DrawBlurTriangle(uvMin, uvMax, device);
    PostProcess_LargeBufferTexture(out, quarterWidth, quarterHeight, kFormatA8R8G8B8, 0, nullptr);
    D3DDevice_Resolve(device, 0, nullptr, out, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    D3DDevice_SetTexture(device, 0, out, kSampler0);
    D3DDevice_SetPixelShader(device, g_quickBlurOffsetPixelShader);
    const float zero[2] = {0.0f, 0.0f};
    const float two[2] = {2.0f, 2.0f};
    DepthOfField_DrawBlurTriangle(zero, two, device);
    D3DDevice_Resolve(device, 0, nullptr, out, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    D3DDevice_SetRenderTarget(device, 0, target);
    D3DDevice_SetDepthStencilSurface(device, depth);
    if (target)
        D3DResource_Release(target);
    if (depth)
        D3DResource_Release(depth);
    D3DDevice_SetViewport(device, &saved);
    D3DDevice_SetTexture(device, 0, nullptr, kSampler0);
    return out;
}

// 0x822EA540. Constant 192 holds the inverse spans of g_depthOfFieldRanges's two ranges and their far ends, 193 the
// projection's depth terms; 194 repeats 192 with the strength, which fades from g_depthOfFieldFadeStart on.
void DepthOfField_SetRenderState(int32_t viewport, D3DDevice* device, D3DTexture* scene, D3DTexture* depth,
                          D3DTexture* blurred)
{
    const ViewportView& slot = g_viewportViews[viewport];
    const Matrix44& projection = slot.isActive ? slot.projection : g_projectionMatrix;
    const float* const range = g_depthOfFieldRanges;
    float constants[2][4];
    constants[0][0] = 1.0f / std::max(std::fabs(range[2] - range[0]), 1e-5f);
    constants[0][1] = 1.0f / std::max(std::fabs(range[1] - range[3]), 1e-5f);
    constants[0][2] = range[2];
    constants[0][3] = range[3];
    float strength = range[4];
    if (g_depthOfFieldFadeEnd != g_depthOfFieldFadeStart)
    {
        const Matrix44& view = slot.isActive ? slot.view : g_viewMatrix;
        const float offset = -(view.r[3].x * view.r[1].x + (view.r[3].z * view.r[1].z + view.r[3].y * view.r[1].y));
        if (offset < g_depthOfFieldFadeEnd)
            strength = (offset - g_depthOfFieldFadeStart) / (g_depthOfFieldFadeEnd - g_depthOfFieldFadeStart) * range[4];
    }
    strength *= g_graphicsQuality.depthOfField; // port only
    constants[1][0] = projection.r[2].z;
    constants[1][1] = -projection.r[3].z;
    constants[1][2] = -projection.r[2].w;
    constants[1][3] = projection.r[3].w;
    D3DDevice_SetPixelShaderConstantF(device, 192, &constants[0][0], 2, 0x8000);
    device->pixelConstant194[0] = constants[0][0];
    device->pixelConstant194[1] = constants[0][1];
    device->pixelConstant194[2] = constants[0][2];
    device->pixelConstant194[3] = strength;
    device->dirtyPixelConstants |= 0x8000;

    D3DDevice_SetTexture(device, 0, scene, kSampler0);
    D3DDevice_SetSamplerMinFilter(device, 0, 0);
    D3DDevice_SetSamplerMagFilter(device, 0, 0);
    SetSamplerAddressModes(device, 0, 2, 2);
    D3DDevice_SetTexture(device, 1, depth, kSampler1);
    D3DDevice_SetSamplerMinFilter(device, 1, 0);
    D3DDevice_SetSamplerMagFilter(device, 1, 0);
    SetSamplerAddressModes(device, 1, 2, 2);
    D3DDevice_SetTexture(device, 2, blurred, kSampler2);

    SetDepthTest(device, 1);
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    device->depthStencil |= 0x70;
    device->dirtyStates |= 0x20800;
    device->stencilEnabled = 0;
    device->depthStencil &= ~1u;
    device->dirtyStates |= 0x20800;
}

// 0x8225C078
void DepthOfField_DrawScreenTriangle(const float* uvMin, const float* uvMax, D3DDevice* device)
{
    SetUnitToClip(device);
    D3DDevice* const global = g_device;
    global->vertexDeclaration = g_position2TextureX2Decl;
    global->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, g_textureX2VertexShader);
    if (auto* const vertices = static_cast<float*>(D3DDevice_BeginVertices(device, kTriangleList, 3, 24)))
    {
        const float data[18] = {0.0f, 0.0f, uvMin[0], uvMin[1], 0.0f, 0.0f, 2.0f, 0.0f, uvMax[0],
                                uvMin[1], 2.0f, 0.0f, 0.0f, 2.0f, uvMin[0], uvMax[1], 0.0f, 2.0f};
        std::copy(data, data + 18, vertices);
        device->commandPosition = device->verticesEnd;
    }
}

// 0x822EA950. Unbinds samplers 2 and 3 and puts back the usual blend and depth state.
void DepthOfField_RestoreRenderState(D3DDevice* device)
{
    D3DDevice_SetTexture(device, 2, nullptr, kSampler2);
    D3DDevice_SetTexture(device, 3, nullptr, kSampler3);
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x60u;
    device->dirtyStates |= 0x800;
    device->dirtyStates |= 0x20000;
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= 1ull << 35;
}

// 0x8226D880
Vec4 Fog_GetDepthFactors()
{
    const Camera* const camera = g_currentCamera;
    const float nearPlane = camera->nearPlane;
    const float farPlane = camera->farPlane;
    const auto depth = [&](float distance) {
        const float clamped = distance - nearPlane >= 0.0f ? distance : nearPlane;
        return (1.0f - farPlane / clamped) * (nearPlane / (nearPlane - farPlane));
    };
    const auto span = [](float value) { return value - -1e-6f >= 0.0f ? -1e-6f : value; };
    const EnvironmentConstants& fog = g_environmentConstants;
    const float first = depth(fog.fogStart);
    const float second = depth(fog.desaturateStart);
    const float inverseFirst = 1.0f / span(depth(fog.fogEnd) - first);
    const float inverseSecond = 1.0f / span(depth(fog.desaturateEnd) - second);
    return Vec4{inverseFirst, -(inverseFirst * first), inverseSecond, -(inverseSecond * second)};
}

// 0x8225CB70. g_depthTexture's memory seen as a one-level A8R8G8B8 texture.
D3DTexture* Render_GetDepthTextureAsColour(D3DTexture* out)
{
    D3DSurfaceDesc desc;
    D3DTexture_GetLevelDesc(&g_depthTexture, 0, &desc);
    XGSetTextureHeader(desc.width, desc.height, 1, 0, kFormatA8R8G8B8, 0, 0, 0, desc.width * 4, out, nullptr,
                       nullptr);
    XGOffsetBaseTextureAddress(out, g_depthTexture.baseAddressWord & ~0xFFFu, 0);
    return out;
}

// 0x8223CE38
void DepthOfField_DrawWithFog(int32_t viewport, D3DTexture* texture, D3DTexture* texture2)
{
    D3DDevice* const device = g_device;
    D3DDevice_SetShaderGPRAllocation(device, 0, 16, 0x70);
    D3DTexture blurred;
    float uvMin[2];
    float uvMax[2];
    DepthOfField_BlurScene(&blurred, device, texture, uvMin, uvMax);
    D3DDevice_SetPixelShader(device, g_depthOfFieldFogPixelShader);
    DepthOfField_SetRenderState(viewport, device, texture, texture2, &blurred);
    const Vec4 colour = g_environmentConstants.fogColor;
    const Vec4 factors = Fog_GetDepthFactors();
    const float start = g_environmentConstants.fogAmount;
    const float end = g_environmentConstants.desaturation;
    D3DTexture depthView;
    Render_GetDepthTextureAsColour(&depthView);
    D3DDevice_SetTexture(g_device, 3, &depthView, kSampler3);
    for (const uint32_t shift : {10u, 13u, 16u})
    {
        D3DDevice* const global = g_device;
        global->fetchConstants[3][0] = (global->fetchConstants[3][0] & ~(7u << shift)) | (2u << shift);
        global->dirtyFetchConstants |= kSampler3;
    }
    device->pixelConstant195[0] = factors.x;
    device->pixelConstant195[1] = factors.y;
    device->pixelConstant195[2] = factors.z;
    device->pixelConstant195[3] = factors.w;
    device->dirtyPixelConstants |= 0x8000;
    device->pixelConstant196[0] = start;
    device->pixelConstant196[1] = end;
    device->pixelConstant196[2] = 0.0f;
    device->pixelConstant196[3] = 0.0f;
    device->dirtyPixelConstants |= 0x4000;
    device->pixelConstant197[0] = colour.x;
    device->pixelConstant197[1] = colour.y;
    device->pixelConstant197[2] = colour.z;
    device->pixelConstant197[3] = colour.w;
    device->dirtyPixelConstants |= 0x4000;
    DepthOfField_DrawScreenTriangle(uvMin, uvMax, device);
    DepthOfField_RestoreRenderState(device);
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 32, 0x60);
}

// 0x822EA008
void DepthOfField_Draw(int32_t viewport, D3DTexture* texture, D3DTexture* texture2)
{
    D3DDevice* const device = g_device;
    D3DDevice_SetShaderGPRAllocation(device, 0, 16, 0x70);
    D3DTexture blurred;
    float uvMin[2];
    float uvMax[2];
    DepthOfField_BlurScene(&blurred, device, texture, uvMin, uvMax);
    D3DDevice_SetPixelShader(device, g_depthOfFieldPixelShader);
    DepthOfField_SetRenderState(viewport, device, texture, texture2, &blurred);
    DepthOfField_DrawScreenTriangle(uvMin, uvMax, device);
    DepthOfField_RestoreRenderState(device);
    D3DDevice_SetShaderGPRAllocation(g_device, 0, 32, 0x60);
}
