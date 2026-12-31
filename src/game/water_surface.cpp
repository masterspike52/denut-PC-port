#include "game/water_surface.h"

#include <bit>
#include <cfloat>
#include <cmath>

#include "core/caff.h"
#include "game/display.h"
#include "game/entity_math.h"
#include "game/global_shaders.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/render_frame.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

// Read when the sim moves; nothing writes it, so the moved state is always shifted with it.
int32_t g_skipsWaterShift; // 0x82E294E0

namespace
{
constexpr uint32_t kPointList = 1;
constexpr uint32_t kLockFlags = 0x3000000;
constexpr uint32_t kStateFormat = 0x1A22AB60;  // A16B16G16R16F
constexpr uint32_t kScratchFormat = 0x2D22AB9F; // G16R16F
constexpr uint32_t kNormalFormat = 0x2D20014A;  // G8R8
constexpr uint32_t kAverageFormat = 0x2DA2AB5E; // R16F
constexpr uint32_t kExportFormat = 0x4B072402; // the Xbox also keeps bits 0xC0F8 of an uninitialised stack word

uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

// fsel: b where a is at least 0, else c (NaN included).
float Select(float a, float b, float c)
{
    return a >= 0.0f ? b : c;
}

Vec4 Subtract(const Vec4& a, const Vec4& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

void Put(float (&slot)[4], float x, float y, float z, float w)
{
    slot[0] = x;
    slot[1] = y;
    slot[2] = z;
    slot[3] = w;
}

// colourWriteMask1 and colourWriteMask2 to 15, with colourWriteMasks's bits for render targets 1 and 2 following while
// those are bound.
void EnableTargetWrites(D3DDevice* device)
{
    device->colourWriteMask1 = 15;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xF0u) | ((device->renderTarget1 ? 15u : 0u) << 4);
    device->dirtyStates |= 1ull << 37;
    device->colourWriteMask2 = 15;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xF00u) | ((device->renderTarget2 ? 15u : 0u) << 8);
    device->dirtyStates |= 1ull << 37;
}

// Pixel constants 252 to 254 for the diffusion passes: texel steps, the move in texels, then the weights.
float SetDiffusionConstants(const LevelWaterSurfaceSim* surface, D3DDevice* device, int32_t interior, int32_t dx, int32_t dz,
                            float rate, float time)
{
    const float inverse = 1.0f / static_cast<float>(surface->size);
    Put(device->pixelConstant254, inverse, -inverse, 1.0f - inverse, 0.0f);
    device->dirtyPixelConstants |= 1;
    const float span = static_cast<float>(interior);
    const float amount = ((span * span) * rate) * time;
    const float size = static_cast<float>(surface->size);
    const float stepX = static_cast<float>(dx) / size;
    const float stepZ = static_cast<float>(dz) / size;
    Put(device->pixelConstants249To253[4], stepX, stepZ, -stepX, -stepZ);
    device->dirtyPixelConstants |= 1;
    Put(device->pixelConstants249To253[3], amount, 1.0f / (amount * 4.0f + 1.0f), 1.0f, 1.0f);
    device->dirtyPixelConstants |= 1;
    return amount;
}

// Pixel constants 252 to 254 for the advection passes.
void SetAdvectionConstants(const LevelWaterSurfaceSim* surface, D3DDevice* device, int32_t interior, float time, float third)
{
    const float size = static_cast<float>(surface->size);
    Put(device->pixelConstant254, static_cast<float>(interior) * time, 1.0f / size, third, size);
    device->dirtyPixelConstants |= 1;
    const float inverse = 1.0f / static_cast<float>(surface->size);
    Put(device->pixelConstants249To253[4], inverse, -inverse, 1.0f - inverse, 0.0f);
    device->dirtyPixelConstants |= 1;
    const float inner = static_cast<float>(surface->size - 2);
    Put(device->pixelConstants249To253[3], 1.0f / inner, inner, 1.0f - inverse, 0.0f);
    device->dirtyPixelConstants |= 1;
}
} // namespace

// 0x82389160.
LevelWaterSurfaceSim* LevelWaterSurfaceSim_Init(LevelWaterSurfaceSim* surface, GameWorld* world, LevelWater* water,
                                              const Vec4* corners, int32_t size)
{
    surface->size = size;
    surface->world = world;
    surface->water = water;
    surface->isCleared = 0;
    surface->corner = corners[0];
    surface->cornerX = corners[1];
    surface->cornerZ = corners[2];
    surface->cornerXZ = corners[3];
    const uint32_t side = static_cast<uint32_t>(size);
    surface->stateTexture = D3DDevice_CreateTexture(side, side, 1, 1, 0, kStateFormat, 0, 3);
    surface->scratchTexture = D3DDevice_CreateTexture(side, side, 1, 1, 0, kScratchFormat, 0, 3);
    surface->normalMap = D3DDevice_CreateTexture(side, side, 1, 1, 0, kNormalFormat, 0, 3);
    const uint32_t half = static_cast<uint32_t>(size >> 1);
    surface->densityTexture = D3DDevice_CreateTexture(half, half, 1, 1, 0, kAverageFormat, 0, 3);
    surface->renderTarget = D3DDevice_CreateSurface(side, side, kStateFormat, 0, nullptr);
    surface->unk6C = D3DDevice_CreateSurface(side, side, kStateFormat, 0, nullptr);
    D3DVertexBuffer* const buffer = D3DDevice_CreateVertexBuffer(16, 0x200, 0);
    surface->densityBuffer = buffer;
    const uint32_t base = Caff_Address(buffer->data);
    surface->averageDensity =
        static_cast<float*>(D3DResource_Lock(buffer, 10, 0, base, 0, base, buffer->size, 0, kLockFlags));
    surface->averageDensity[0] = 0.5f;
    D3DResource_Unlock(surface->densityBuffer, Caff_Address(surface->densityBuffer->data), 0);
    LevelWaterSurfaceSim_Clear(surface, g_device);
    return surface;
}

// 0x8238A0C8.
void Render_DrawFullscreenAndResolve(const LevelWaterSurfaceSim* surface, D3DDevice* device, D3DTexture* source,
                                     D3DTexture* destination)
{
    D3DDevice_SetTexture(device, 0, source, SamplerBit(0));
    const uint32_t size = static_cast<uint32_t>(surface->size);
    Render_DrawFullscreenTriangleUnitUV(size, size, device);
    D3DDevice_Resolve(device, 0, nullptr, destination, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
}

// 0x8238A148.
void LevelWaterSurfaceSim_Clear(LevelWaterSurfaceSim* surface, D3DDevice* device)
{
    if (surface->isCleared && g_isOnline)
        return;
    D3DSurface* const target = device->renderTarget;
    if (target)
        D3DResource_AddRef(target);
    D3DDevice_SetRenderTarget(device, 0, surface->renderTarget);
    auto* const depth = static_cast<D3DSurface*>(device->depthStencilSurface);
    if (depth)
        D3DResource_AddRef(depth);
    D3DDevice_SetDepthStencilSurface(device, nullptr);
    EnableTargetWrites(device);
    D3DDevice_SetAlphaBlendEnable(device, 0);
    const Vec4 zero{}; // unk_82000FE0
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    D3DDevice_ClearF(device, 1, nullptr, &zero, 0.0f, 0);
    D3DDevice_Resolve(device, 0, nullptr, surface->scratchTexture, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
    const Vec4 half{0.5f, 0.5f, 0.0f, 0.0f}; // unk_82168930
    D3DDevice_ClearF(device, 1, nullptr, &half, 0.0f, 0);
    D3DDevice_Resolve(device, 0, nullptr, surface->stateTexture, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
    D3DDevice_Resolve(device, 0, nullptr, surface->normalMap, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
    D3DDevice_SetRenderTarget(device, 0, target);
    if (target)
        D3DResource_Release(target);
    D3DDevice_SetDepthStencilSurface(device, depth);
    if (depth)
        D3DResource_Release(depth);
    surface->timeSincePlayer = surface->water->simHoldTime + surface->water->simFadeTime;
    surface->resetsPosition = 1;
    surface->isCleared = 1;
}

// 0x8238A3B0. Saves the bound targets and depth, draws into renderTarget with clamped point sampling on samplers 0 to
// 2.
void LevelWaterSurfaceSim_BeginPasses(const LevelWaterSurfaceSim* surface, D3DDevice* device, D3DSurface** targets,
                             D3DSurface** depth)
{
    D3DSurface* const bound[3] = {device->renderTarget, device->renderTarget1, device->renderTarget2};
    for (int i = 0; i < 3; ++i)
    {
        if (bound[i])
            D3DResource_AddRef(bound[i]);
        targets[i] = bound[i];
    }
    D3DDevice_SetRenderTarget(device, 0, surface->renderTarget);
    auto* const stencil = static_cast<D3DSurface*>(device->depthStencilSurface);
    if (stencil)
        D3DResource_AddRef(stencil);
    *depth = stencil;
    D3DDevice_SetDepthStencilSurface(device, nullptr);
    EnableTargetWrites(device);
    D3DDevice_SetAlphaBlendEnable(device, 0);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    for (uint32_t sampler = 0; sampler < 3; ++sampler)
    {
        D3DDevice_SetSamplerMagFilter(device, sampler, 0);
        D3DDevice_SetSamplerMinFilter(device, sampler, 0);
        uint32_t* const fetch = device->fetchConstants[sampler];
        fetch[3] &= ~0x01800000u;
        device->dirtyFetchConstants |= SamplerBit(sampler);
        fetch[0] = (fetch[0] & ~0x1C00u) | (2u << 10);
        device->dirtyFetchConstants |= SamplerBit(sampler);
        fetch[0] = (fetch[0] & ~0xE000u) | (2u << 13);
        device->dirtyFetchConstants |= SamplerBit(sampler);
    }
}

// 0x8238A568.
void Render_RestoreSavedRenderTargets(D3DDevice* device, D3DSurface* const* targets, D3DSurface* depth)
{
    for (uint32_t i = 0; i < 3; ++i)
    {
        D3DDevice_SetRenderTarget(device, i, targets[i]);
        if (targets[i])
            D3DResource_Release(targets[i]);
        D3DDevice_SetTexture(device, i, nullptr, SamplerBit(i));
    }
    D3DDevice_SetDepthStencilSurface(device, depth);
    if (depth)
        D3DResource_Release(depth);
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
}

// 0x823896F8. While the player is in the water, the eviction pass pushes the state around them; then the
// attenuation pass always runs.
void LevelWaterSurfaceSim_EvictAndAttenuate(LevelWaterSurfaceSim* surface, D3DDevice* device, const Vec4* player, const Vec4* alongX,
                             const Vec4* alongZ, int32_t dx, int32_t dz, float push, float evictionStrength, float evictionDensity,
                             int32_t inWater)
{
    constexpr float kAttenuationScale = 0x1.AAAAA4p+2f; // flt_8210A33C, about 6.67
    constexpr float kAttenuationOffset = 0x1.147AE6p-4f; // flt_8210A348, about 0.0675
    if (inWater)
    {
        D3DDevice_SetVertexShader(device, g_textureVertexShader);
        D3DDevice_SetPixelShader(device, g_waterEvictionPixelShader);
        D3DDevice_SetBoolConstants(device, 0, &inWater, 1);
        Put(device->pixelConstant254, (alongZ->x + alongX->x) * surface->simU + surface->corner.x,
            (alongZ->z + alongX->z) * surface->simV + surface->corner.z, evictionDensity, push * push);
        device->dirtyPixelConstants |= 1;
        const float scale = surface->simShare;
        Put(device->pixelConstants249To253[4], scale * alongX->x, scale * alongX->z, scale * alongZ->x, scale * alongZ->z);
        device->dirtyPixelConstants |= 1;
        Put(device->pixelConstants249To253[3], player->x, player->y, player->z, push);
        device->dirtyPixelConstants |= 1;
        Put(device->pixelConstants249To253[2], surface->playerPosition.x, surface->playerPosition.y, surface->playerPosition.z, surface->playerPosition.w);
        device->dirtyPixelConstants |= 2;
        const float size = static_cast<float>(surface->size);
        const float inner = static_cast<float>(surface->size - 2);
        Put(device->pixelConstants249To253[1], -1.0f / size, (size - 1.0f) / size, size / inner, evictionStrength);
        device->dirtyPixelConstants |= 2;
        const float sizeAgain = static_cast<float>(surface->size);
        const float stepX = static_cast<float>(dx) / sizeAgain;
        const float stepZ = static_cast<float>(dz) / sizeAgain;
        Put(device->pixelConstants249To253[0], stepX, stepZ, -stepX, -stepZ);
        device->dirtyPixelConstants |= 2;
        Render_DrawFullscreenAndResolve(surface, device, surface->stateTexture, surface->stateTexture);
    }
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_waterAttenuationPixelShader);
    Put(device->pixelConstant254, static_cast<float>(surface->size), kAttenuationScale, kAttenuationOffset, 0.5f);
    device->dirtyPixelConstants |= 1;
    Put(device->pixelConstants249To253[4], 1.0f / static_cast<float>(surface->size - 1), kAttenuationScale, kAttenuationOffset, 0.5f);
    device->dirtyPixelConstants |= 1;
    Render_DrawFullscreenAndResolve(surface, device, surface->stateTexture, surface->stateTexture);
}

// 0x82389340. Averages the density down into densityTexture by halves to 8 texels, corrects the state by it, and
// exports the average for next time. The Xbox hands the last size to the correction as raw float bits.
void LevelWaterSurfaceSim_CorrectDensity(LevelWaterSurfaceSim* surface, D3DDevice* device)
{
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_waterDensityPixelShader);
    D3DDevice_SetTexture(device, 0, surface->stateTexture, SamplerBit(0));
    const float uvMin[2] = {0.0f, 0.0f};
    float scale = 2.0f; // flt_820FF0B0
    D3DRect rect{0, 0, 0, 0};
    for (int32_t size = surface->size >> 1; size >= 8; size >>= 1)
    {
        const float uvMax[2] = {scale, scale};
        rect.x2 = size;
        rect.y2 = size;
        Render_DrawFullscreenTriangle(static_cast<uint32_t>(size), static_cast<uint32_t>(size), uvMin, uvMax, device);
        D3DDevice_Resolve(device, 0, &rect, surface->densityTexture, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
        if (size == surface->size >> 1)
            D3DDevice_SetTexture(device, 0, surface->densityTexture, SamplerBit(0));
        if (size > surface->size >> 2)
            scale *= 2.0f;
    }

    D3DDevice_SetPixelShader(device, g_waterDensityFixPixelShader);
    const LevelWater* const water = surface->water;
    const float offset = 0.5f - surface->averageDensity[0];
    float strength;
    if (surface->timeSincePlayer < water->simHoldTime)
        strength = 1.0f - water->densityDrift;
    else
        strength = (1.0f - (surface->timeSincePlayer - water->simHoldTime) / water->simFadeTime) * (1.0f - water->densityDrift);
    Put(device->pixelConstant254, offset, strength, std::bit_cast<float>(rect.x2), std::bit_cast<float>(rect.y2));
    device->dirtyPixelConstants |= 1;
    Render_DrawFullscreenAndResolve(surface, device, surface->stateTexture, surface->stateTexture);
    LevelWaterSurfaceSim_ExportAverageDensity(surface, device);
}

// 0x82389540. One point whose vertex shader exports densityTexture's average into densityBuffer, for averageDensity.
void LevelWaterSurfaceSim_ExportAverageDensity(LevelWaterSurfaceSim* surface, D3DDevice* device)
{
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_BeginExport(device, 0, surface->densityBuffer, 0);
    device->vertexDeclaration = g_vertexDeclarations[0].declaration;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_waterDensityVertexShader);
    D3DDevice_SetPixelShader(device, g_solidPixelShader);
    uint32_t(&size)[4] = device->vertexConstants254To255[0];
    size[0] = std::bit_cast<uint32_t>(1.0f / static_cast<float>(surface->size));
    size[1] = 0x4B000000;
    size[2] = kExportFormat;
    size[3] = 0x4B000001;
    device->dirtyVertexConstants |= 1;
    D3DDevice_SetTexture(device, 0, surface->densityTexture, SamplerBit(0));
    uint32_t(&stream)[4] = device->vertexConstants254To255[1];
    stream[0] = (D3D_GpuAddress(surface->averageDensity) >> 2) | 0x40000000;
    stream[1] = 0x4B000000;
    stream[2] = kExportFormat;
    stream[3] = 0x4B000001;
    device->dirtyVertexConstants |= 1;
    D3DDevice_SetStreamSource(device, 0, nullptr, 0, 0, 1);
    D3DDevice_DrawVertices(device, kPointList, 0, 1);
    D3DDevice_EndExport(device, 0, surface->densityBuffer, 0);
    D3DDevice_ReadBackExport(device, surface->densityBuffer);
    D3DDevice_SetTexture(device, 0, nullptr, SamplerBit(0));
}

// 0x82389BE8. The vector diffusion of one component (1 or 2), scratchTexture into stateTexture, passes times.
void LevelWaterSurfaceSim_DiffuseVector(LevelWaterSurfaceSim* surface, D3DDevice* device, int32_t interior, int32_t component,
                             int32_t dx, int32_t dz, int32_t passes, float rate, float time)
{
    D3DDevice_SetTexture(device, 1, surface->stateTexture, SamplerBit(1));
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_waterDiffuseVectorPixelShader);
    const float amount = SetDiffusionConstants(surface, device, interior, dx, dz, rate, time);
    const float weight = 1.0f / (amount * 4.0f + 1.0f);
    const int32_t first = component == 1;
    D3DDevice_SetBoolConstants(device, 0, &first, 1);
    Put(device->pixelConstants249To253[2], 0.0f, weight, 1.0f, 1.0f);
    device->dirtyPixelConstants |= 2;
    Render_DrawFullscreenAndResolve(surface, device, surface->scratchTexture, surface->stateTexture);
    if (passes > 1)
    {
        Put(device->pixelConstants249To253[3], amount, 1.0f / (amount * 4.0f + 1.0f), 0.0f, 1.0f);
        device->dirtyPixelConstants |= 1;
        for (int32_t i = passes - 1; i != 0; --i)
            Render_DrawFullscreenAndResolve(surface, device, surface->scratchTexture, surface->stateTexture);
    }
}

// 0x823899F8. The scalar diffusion, stateTexture into itself, passes times.
void LevelWaterSurfaceSim_DiffuseScalar(LevelWaterSurfaceSim* surface, D3DDevice* device, int32_t interior, int32_t dx, int32_t dz,
                             int32_t passes, float rate, float time)
{
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_waterDiffuseScalarPixelShader);
    const float amount = SetDiffusionConstants(surface, device, interior, dx, dz, rate, time);
    const float weight = 1.0f / (amount * 4.0f + 1.0f);
    Put(device->pixelConstants249To253[2], 0.5f, weight, 1.0f, 1.0f);
    device->dirtyPixelConstants |= 2;
    Render_DrawFullscreenAndResolve(surface, device, surface->stateTexture, surface->stateTexture);
    if (passes > 1)
    {
        Put(device->pixelConstants249To253[3], amount, 1.0f / (amount * 4.0f + 1.0f), 0.0f, 1.0f);
        device->dirtyPixelConstants |= 1;
        for (int32_t i = passes - 1; i != 0; --i)
            Render_DrawFullscreenAndResolve(surface, device, surface->stateTexture, surface->stateTexture);
    }
}

// 0x82389F60. The vector advection, stateTexture into scratchTexture.
void LevelWaterSurfaceSim_AdvectVector(LevelWaterSurfaceSim* surface, D3DDevice* device, int32_t interior, float time)
{
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_waterAdvectVectorPixelShader);
    D3DDevice_SetTexture(device, 1, surface->scratchTexture, SamplerBit(1));
    const int32_t first = 0;
    D3DDevice_SetBoolConstants(device, 0, &first, 1);
    SetAdvectionConstants(surface, device, interior, time, 0.0f);
    Render_DrawFullscreenAndResolve(surface, device, surface->stateTexture, surface->scratchTexture);
}

// 0x82389E10. The scalar advection, stateTexture into itself.
void LevelWaterSurfaceSim_AdvectScalar(LevelWaterSurfaceSim* surface, D3DDevice* device, int32_t interior, float time)
{
    D3DDevice_SetTexture(device, 1, surface->scratchTexture, SamplerBit(1));
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_waterAdvectScalarPixelShader);
    SetAdvectionConstants(surface, device, interior, time, 0.5f);
    Render_DrawFullscreenAndResolve(surface, device, surface->stateTexture, surface->stateTexture);
}

// 0x8238A618. The sim snaps to texels under the player; the player's push fades with their height above the water.
// It stops once the player has been out for simHoldTime plus simFadeTime, clearing itself as it does.
void LevelWaterSurfaceSim_Step(LevelWaterSurfaceSim* surface, D3DDevice* device, float time, float radius,
                             [[maybe_unused]] LevelWater* water, const RendererPlayer* player)
{
    if (g_isOnline)
        return;
    LevelWater* const settings = surface->water;
    const Vec4 position = player->point;
    const Vec4 alongX = Subtract(surface->cornerX, surface->corner);
    const Vec4 alongZ = Subtract(surface->cornerZ, surface->corner);
    float push = settings->playerPush;
    const float reach = settings->pushReach + 0.3f; // flt_821003F8
    const float vectorRate = settings->vectorDiffusion;
    const float scalarRate = settings->scalarDiffusion;
    const float evictionStrength = settings->evictionStrength;
    const float evictionDensity = settings->evictionDensity;
    int32_t inWater = 1;
    int32_t dx = 0;
    int32_t dz = 0;
    if (push > 0.0f)
    {
        float height = -FLT_MAX; // flt_82109974
        const bool found = LevelWater_GetHeight(settings, &position.x, &height, nullptr, 0);
        const float depth = std::fabs(height - position.y);
        if (!found || depth > radius)
        {
            push = 0.0f;
            inWater = 0;
        }
        else
        {
            surface->timeSincePlayer = 0.0f;
            const float inverse = 1.0f / radius;
            push = std::sqrt(radius * radius - depth * depth) * inverse * push;
            if (push > 0.0f && position.y > height)
            {
                float share = reach - (position.y - height) * inverse;
                share = share > 1.0f ? 1.0f : (share >= 0.0f ? share : 0.0f);
                push = share * push;
            }
        }
    }
    else
    {
        inWater = 0;
    }

    const float size = static_cast<float>(surface->size);
    const float width = alongZ.x + alongX.x;
    const float length = alongZ.z + alongX.z;
    surface->simShare = settings->simShare;
    const float cellX = (width * settings->simShare) / size;
    const float toCellX = 1.0f / cellX;
    const float cellZ = (length * settings->simShare) / size;
    const float toCellZ = 1.0f / cellZ;
    const float cornerX =
        static_cast<float>(std::floor(static_cast<double>((position.x - surface->corner.x) * toCellX))) * cellX +
        surface->corner.x;
    const float cornerZ =
        static_cast<float>(std::floor(static_cast<double>((position.z - surface->corner.z) * toCellZ))) * cellZ +
        surface->corner.z;
    if (surface->resetsPosition)
    {
        surface->playerPosition = position;
        surface->resetsPosition = 0;
        surface->simZ = cornerZ;
        surface->simX = cornerX;
    }
    else if (cornerX != surface->simX || cornerZ != surface->simZ)
    {
        dx = static_cast<int32_t>((surface->simX - cornerX) * toCellX);
        dz = static_cast<int32_t>((surface->simZ - cornerZ) * toCellZ);
        if (g_skipsWaterShift)
        {
            dz = 0;
            dx = 0;
        }
        surface->simZ = cornerZ;
        surface->simX = cornerX;
    }

    const float scale = surface->simShare;
    const float limit = 1.0f - scale;
    const float u = (cornerX - surface->corner.x) / width - scale * 0.5f;
    const float v = (cornerZ - surface->corner.z) / length - scale * 0.5f;
    const float low = Select(u, u, 0.0f);
    const float lowV = Select(v, v, 0.0f);
    surface->simV = Select(lowV - limit, limit, lowV);
    surface->simU = Select(low - limit, limit, low);
    if (surface->timeSincePlayer >= settings->simHoldTime + settings->simFadeTime)
        return;

    D3DSurface* targets[3];
    D3DSurface* depth;
    LevelWaterSurfaceSim_BeginPasses(surface, device, targets, &depth);
    if (!inWater)
    {
        surface->timeSincePlayer += time;
        if (!(surface->timeSincePlayer < surface->water->simHoldTime + surface->water->simFadeTime))
            LevelWaterSurfaceSim_Clear(surface, device);
    }
    LevelWaterSurfaceSim_EvictAndAttenuate(surface, device, &position, &alongX, &alongZ, dx, dz, push, evictionStrength, evictionDensity,
                            inWater);
    LevelWaterSurfaceSim_CorrectDensity(surface, device);
    const int32_t passes = surface->water->diffusionPasses;
    LevelWaterSurfaceSim_DiffuseVector(surface, device, surface->size - 2, 1, dx, dz, passes, vectorRate, time);
    LevelWaterSurfaceSim_DiffuseVector(surface, device, surface->size - 2, 2, dx, dz, passes, vectorRate, time);
    LevelWaterSurfaceSim_AdvectVector(surface, device, surface->size - 2, time);
    LevelWaterSurfaceSim_DiffuseScalar(surface, device, surface->size - 2, dx, dz, surface->water->diffusionPasses, scalarRate, time);
    LevelWaterSurfaceSim_AdvectScalar(surface, device, surface->size - 2, time);

    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_waterCopyPixelShader);
    D3DDevice_SetTexture(device, 1, surface->stateTexture, SamplerBit(1));
    Render_DrawFullscreenAndResolve(surface, device, surface->scratchTexture, surface->stateTexture);
    surface->playerPosition = position;
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_waterNormalPixelShader);
    Put(device->pixelConstant254, surface->water->normalFlatness, alongX.y, alongX.z, alongX.w);
    device->dirtyPixelConstants |= 1;
    Render_DrawFullscreenAndResolve(surface, device, surface->stateTexture, surface->normalMap);
    Render_RestoreSavedRenderTargets(device, targets, depth);
}
