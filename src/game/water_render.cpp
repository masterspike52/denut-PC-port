#include "game/water_render.h"

#include <bit>
#include <cmath>

#include "core/caff.h"
#include "game/asset_handlers.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/global_shaders.h"
#include "game/graphics_quality.h"
#include "game/multiplayer.h"
#include "game/post_process.h"
#include "game/render_frame.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

namespace
{
template <class T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

// depthStencil bit 0 follows stencilEnabled while depthStencilSurface is set.
void SetStencilTest(D3DDevice* device, uint32_t value)
{
    device->stencilEnabled = value;
    device->depthStencil = (device->depthStencil & ~1u) | ((device->depthStencilSurface ? value : 0) & 1);
    device->dirtyStates |= 0x20800;
}

// The Xbox writes one byte of stencilMasks, counted from the high end, then dirties it.
void SetStencilByte(D3DDevice* device, uint32_t index, uint8_t value)
{
    const uint32_t shift = (3 - index) * 8;
    device->stencilMasks = (device->stencilMasks & ~(0xFFu << shift)) | (static_cast<uint32_t>(value) << shift);
    device->dirtyStates |= 0x10000000;
}

uint8_t GetStencilByte(const D3DDevice* device, uint32_t index)
{
    return static_cast<uint8_t>(device->stencilMasks >> ((3 - index) * 8));
}

// The dirty bit that covers a shader constant: one bit per four, from bit 63 down.
uint64_t ConstantBit(uint32_t reg)
{
    return (1ull << 63) >> (reg / 4);
}

void SetVs(D3DDevice* device, uint32_t reg, const Vec4& value)
{
    D3DDevice_SetVertexShaderConstantF(device, reg, &value.x, 1, ConstantBit(reg));
}

void SetPs(D3DDevice* device, uint32_t reg, const Vec4& value)
{
    D3DDevice_SetPixelShaderConstantF(device, reg, &value.x, 1, ConstantBit(reg));
}

uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

// Sets one 3-bit field of the sampler's fetch word 0 and dirties the sampler.
void SetFetchField(D3DDevice* device, uint32_t sampler, uint32_t shift, uint32_t value)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~(7u << shift)) | ((value & 7) << shift);
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

// Binds the texture to the sampler, then sets its fetch fields at bits 10, 13 and 16.
void Bind(D3DDevice* device, const TextureAsset* texture, uint32_t sampler, uint32_t a, uint32_t b, uint32_t c)
{
    TextureRecord_BindToSampler(reinterpret_cast<const TextureRecord*>(texture), sampler);
    SetFetchField(device, sampler, 10, a);
    SetFetchField(device, sampler, 13, b);
    SetFetchField(device, sampler, 16, c);
}

// Sampler 7 or 8 for the water: fields 2, 2, point filters and fetch word 3's bits 23 and 24 set to 2.
void SetSceneSampler(D3DDevice* device, uint32_t sampler, D3DTexture* texture)
{
    D3DDevice_SetTexture(device, sampler, texture, SamplerBit(sampler));
    SetFetchField(device, sampler, 10, 2);
    SetFetchField(device, sampler, 13, 2);
    D3DDevice_SetSamplerMagFilter(device, sampler, 1);
    D3DDevice_SetSamplerMinFilter(device, sampler, 1);
    uint32_t& word = device->fetchConstants[sampler][3];
    word = (word & ~0x01800000u) | 0x01000000u;
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

// A memory export stream in vertex constant 255. The Xbox also keeps bits 0xC0F8 of an uninitialised stack word in
// the format.
void SetExportStream(D3DDevice* device, const void* data, uint32_t format, uint32_t count)
{
    const float stream[4] = {
        std::bit_cast<float>((D3D_GpuAddress(data) >> 2) | 0x40000000u),
        std::bit_cast<float>(0x4B000000u),
        std::bit_cast<float>(format),
        std::bit_cast<float>(0x4B000000u | count),
    };
    D3DDevice_SetVertexShaderConstantF(device, 255, stream, 1, 1);
}

// tessellationMode's low 2 bits to 2 and maxTessellationLevel to 15.
void SetTessellation(D3DDevice* device)
{
    device->tessellationMode = (device->tessellationMode & ~3u) | 2;
    device->dirtyFetchConstants |= 1ull << 49;
    device->maxTessellationLevel = 15.0f;
    device->dirtyFetchConstants |= 1ull << 48;
}

float Min(float x, float y)
{
    return x < y ? x : y;
}

float Max(float x, float y)
{
    return x > y ? x : y;
}

float Byte(uint8_t value)
{
    constexpr float kByteScale = 1.0f / 255.0f; // flt_82109874
    return static_cast<float>(value) * kByteScale;
}
} // namespace

// 0x8223B818. Skipped for a viewport flagged in skipsDrawing. Matrix_Inverse of the view is taken and dropped, as is a
// second GetViewport.
void LevelWater_Render(LevelWater* water, int32_t viewport, const Matrix44* projection)
{
    D3DDevice* const device = g_device;
    if (viewport < 0 || water->skipsDrawing[viewport] || water->bodyCount <= 0)
        return;

    const uint8_t saved3 = GetStencilByte(device, 3);
    const uint8_t saved1 = GetStencilByte(device, 1);
    device->depthStencil = (device->depthStencil & ~0x1C000u) | 0x8000u;
    device->dirtyStates |= 0x800;
    device->depthStencil |= 0x700;
    device->dirtyStates |= 0x800;
    SetStencilTest(device, 1);
    SetStencilByte(device, 3, saved3 | 0x40);
    SetStencilByte(device, 1, (saved1 & 0x3B) | 0x40);
    D3DDevice_SetShaderGPRAllocation(device, 0, 36, 92);

    D3DViewport current;
    D3DDevice_GetViewport(device, &current);
    D3DTexture* const lower = PostProcess_GetCurrentViewportCopy(0);
    D3DTexture* const scene = PostProcess_GetViewportDepth();
    D3DDevice_SetViewport(device, &current);
    D3DRect rect;
    Viewport_GetSplitScreenPixelRect(static_cast<uint32_t>(viewport), &rect, scene);
    D3DDevice_Resolve(device, 0, &rect, lower, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
    D3DDevice_Resolve(device, 0x14 | kResolveBriefWords, &rect, scene, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    const ViewportView& slot = g_viewportViews[viewport];
    const Matrix44 view = slot.isActive ? slot.view : g_viewMatrix;
    const Matrix44 project = projection ? *projection : (slot.isActive ? slot.projection : g_projectionMatrix);

    LevelWaterBody* bodies[8];
    int32_t count = 0;
    for (LevelWaterBody* body : water->bodies)
    {
        if (body)
            bodies[count++] = body;
    }
    if (count > 0)
    {
        device->halfPixelOffset |= 1;
        device->dirtyMiscStates |= 1ull << 35;
        for (int32_t i = 0; i < count; ++i)
            LevelWaterBody_Render(bodies[i], device, &view, &project, viewport);
        device->halfPixelOffset &= ~1u;
        device->dirtyMiscStates |= 1ull << 35;
        Render_ResetDeviceState();
    }
    SetStencilByte(device, 3, saved3 & 0xBF);
}

// 0x821C33B8.
void LevelWaterSurfaceSim_SetAreaConstants(const LevelWaterSurfaceSim* source, D3DDevice* device)
{
    const Vec4 value = {source->simU, source->simShare + source->simU, source->simV, source->simV + source->simShare};
    D3DDevice_SetPixelShaderConstantF(device, 255, &value.x, 1, 1);
    D3DDevice_SetVertexShaderConstantF(device, 255, &value.x, 1, 1);
}

// 0x82388DC8. rippleSpeed over the ripple frames, times the world's time.
float LevelWaterBody_GetRippleCycleShare(const LevelWaterBody* body)
{
    const float time = body->world->clock.time;
    const auto frames = static_cast<uint8_t>(TextureAsset_GetFrameCount(body->sheet->rippleFrames));
    const float value = body->sheet->rippleSpeed / static_cast<float>(frames) * time;
    return value - static_cast<float>(std::floor(static_cast<double>(value)));
}

// 0x82386B10. A flagged layer eases height to targetHeight at speed a second; once there the flag goes, and the body's
// layerEnabled for it is cleared with bit 30, else put back. A current ends once it has run past its time.
void LevelWaterBody_StepLevelsAndCurrent(LevelWaterBody* body, float time)
{
    for (int32_t i = 0; i < 2; ++i)
    {
        auto& layer = body->layers[i];
        const uint32_t flags = layer.flags;
        if (!(flags & 0x80000000u))
            continue;
        const float gap = layer.targetHeight - layer.height;
        if (std::fabs(gap) >= layer.speed * time)
        {
            layer.height = gap <= 0.0f ? layer.height - layer.speed * time : layer.height + layer.speed * time;
            continue;
        }
        layer.height = layer.targetHeight;
        layer.flags = flags & 0x7FFFFFFFu;
        if (flags & 0x40000000u)
            body->layerEnabled[i] = 0;
        else
            body->layerEnabled[i] = i ? body->sheet->gridEnabled : body->sheet->sheetEnabled;
    }
    if (body->hasCurrent)
    {
        body->currentTime += time;
        if (body->currentTime > body->currentDuration)
        {
            body->currentTime = 0.0f;
            body->hasCurrent = 0;
        }
    }
}

// 0x82386BF8. The first call only marks the sheet drawn. `r` follows the four float registers the Xbox keeps a
// vector in across the passes; some constants take lanes of it left over from earlier ones.
void LevelWaterBody_Render(LevelWaterBody* body, D3DDevice* device, const Matrix44* view,
                                      const Matrix44* projection, int32_t viewport)
{
    constexpr float kHalf = 0.5f;                // flt_82000B88
    constexpr float kDegToRad = 0.017453292f;    // flt_820FF5C0
    constexpr float kFramesPerSecond = 24.0f;    // flt_82102C60
    constexpr float kTenth = 0.1f;               // flt_820FF57C
    constexpr double kWaveScale = 0.12;          // dbl_8210A350
    constexpr float kMinDet = 1e-5f;
    constexpr float kMinShore = 0.01f;           // flt_821051C0
    constexpr double kSnapBias = 0.49999999;     // dbl_82109918
    constexpr float kFlowFade = 60.0f;           // flt_820F6DA0
    constexpr float kFlowScale = 1.5f;           // flt_821080B4
    constexpr uint32_t kPoints = 1;
    constexpr uint32_t kSheetPoints = 961;
    LevelWaterSheet* const sheet = body->sheet;
    if (!sheet->hasDrawn)
    {
        sheet->hasDrawn = 1;
        return;
    }

    // The eye, with no camera an unset vector register on the Xbox; zero here.
    Camera* const camera = g_currentCamera;
    sheet->eye = camera ? camera->position : Vec4{};
    if (sheet->eyeSnapX > 0.0f)
    {
        sheet->eye.x = static_cast<float>(std::nearbyint(static_cast<double>(sheet->eye.x / sheet->eyeSnapX) -
                                                           kSnapBias)) * sheet->eyeSnapX;
    }
    if (sheet->eyeSnapZ > 0.0f)
    {
        sheet->eye.z = static_cast<float>(std::nearbyint(static_cast<double>(sheet->eye.z / sheet->eyeSnapZ) -
                                                           kSnapBias)) * sheet->eyeSnapZ;
    }
    for (uint32_t sampler = 0; sampler < 16; ++sampler)
    {
        D3DDevice_SetSamplerMinFilter(device, sampler, 1);
        D3DDevice_SetSamplerMagFilter(device, sampler, 1);
        D3DDevice_SetSamplerMaxMipLevel(device, sampler, 0);
    }

    const Matrix44 viewProjection = Matrix44_Transpose(Matrix44_Multiply(*view, *projection));
    const Matrix44 viewT = Matrix44_Transpose(*view);
    D3DDevice_SetVertexShaderConstantF(device, 0, &viewProjection.r[0].x, 4, 1ull << 63);
    D3DDevice_SetPixelShaderConstantF(device, 8, &viewProjection.r[0].x, 4, 1ull << 61);
    D3DDevice_SetPixelShaderConstantF(device, 12, &viewT.r[0].x, 4, 1ull << 60);

    const Vec4 eye = camera ? camera->position : Vec4{};
    const float nearZ = camera->nearPlane;
    const float farZ = camera->farPlane;
    SetVs(device, 254, sheet->eye);
    SetPs(device, 254, Vec4{eye.x, eye.y, eye.z, 1.0f});
    const float tangent = 1.0f / (1.0f / Math_Tan(g_cameraFov * kHalf * kDegToRad));
    const float aspect = Viewport_GetCameraAspect();
    SetPs(device, 252, Vec4{aspect * tangent, tangent * -1.0f, farZ - nearZ, farZ});
    SetPs(device, 251, Vec4{g_cameraForward.x, g_cameraForward.y, g_cameraForward.z, 0.0f});
    SetPs(device, 250, Vec4{nearZ - farZ, farZ, nearZ * farZ, 0.0f});

    const float time = body->world->clock.time;
    const Vec4 ripple = {sheet->rippleHeight, time, sheet->swellHeight, sheet->piecesPerLength};
    SetVs(device, 253, ripple);
    SetPs(device, 253, ripple);
    const Matrix44& p = *projection;
    SetPs(device, 249, Vec4{-1.0f / p.r[0].x, -1.0f / p.r[1].y, -1.0f - p.r[2].z, p.r[3].z});

    sheet->swellTime = time * kFramesPerSecond * kTenth;
    const float layer = sheet->swellSpeed * sheet->swellTime + sheet->swellOffset;
    SetPs(device, 248, Vec4{sheet->farWaveSpeed * sheet->swellTime + sheet->farWaveOffset, layer, sheet->farWaveScale, sheet->swellScale});
    SetVs(device, 248, Vec4{layer, layer, sheet->swellScale, sheet->swellScale});
    const Vec4& light = g_environmentConstants.lightDirection;
    SetPs(device, 247, light);
    SetPs(device, 246, Vec4{-light.x, light.y, -light.z, light.w});
    SetPs(device, 245, Vec4{sheet->highlightSharpness, sheet->secondHighlightSharpness, sheet->murk,
                            static_cast<float>(static_cast<double>(sheet->distortion) * kWaveScale)});
    // Both highlights are the sun's, which the port's options have an amount for.
    const auto highlight = [amount = g_graphicsQuality.sunlight.load()](const auto& colour, float last)
    { return Vec4{Byte(colour[0]) * amount, Byte(colour[1]) * amount, Byte(colour[2]) * amount, last}; };
    SetPs(device, 244, highlight(sheet->secondHighlightColour, sheet->highlightOpacity));
    SetPs(device, 243, highlight(sheet->highlightColour, sheet->foamStrength));
    SetPs(device, 242, Vec4{sheet->leastReflection, sheet->mostReflection, sheet->reflectionStrength, sheet->sunShare});
    const Vec4 bands = {sheet->swellPhaseSpread, sheet->leastBehind, sheet->blurByDistance, sheet->pullStrength};
    SetVs(device, 241, bands);
    SetPs(device, 241, bands);
    const Vec4 bands2 = {sheet->foamScale, sheet->foamSpeed, sheet->skyStrength, sheet->pullExponent};
    SetVs(device, 240, bands2);
    SetPs(device, 240, bands2);
    SetPs(device, 239, Vec4{Byte(sheet->shoreColour[0]), Byte(sheet->shoreColour[1]), Byte(sheet->shoreColour[2]), sheet->shoreHeightOffset});

    // The sheet's corners: its edges, the inverse of their xz determinant and the xz bounds.
    const Vec4& c0 = sheet->corner;
    const Vec4 du = {sheet->cornerU.x - c0.x, sheet->cornerU.y - c0.y, sheet->cornerU.z - c0.z, sheet->cornerU.w - c0.w};
    const Vec4 dv = {sheet->cornerV.x - c0.x, sheet->cornerV.y - c0.y, sheet->cornerV.z - c0.z, sheet->cornerV.w - c0.w};
    SetVs(device, 238, du);
    SetVs(device, 237, dv);
    const float det = dv.z * du.x - du.z * dv.x;
    const float inverse = std::fabs(det) > kMinDet ? 1.0f / det : 1.0f;
    SetVs(device, 236, Vec4{c0.x, c0.y, c0.z, inverse});
    const float minX = Min(Min(c0.x, sheet->cornerU.x), Min(sheet->cornerV.x, sheet->cornerUV.x));
    const float maxX = Max(Max(c0.x, sheet->cornerU.x), Max(sheet->cornerV.x, sheet->cornerUV.x));
    const float minZ = Min(Min(c0.z, sheet->cornerU.z), Min(sheet->cornerV.z, sheet->cornerUV.z));
    const float maxZ = Max(Max(c0.z, sheet->cornerU.z), Max(sheet->cornerV.z, sheet->cornerUV.z));
    SetVs(device, 235, Vec4{minX, maxX, minZ, maxZ});
    SetVs(device, 234, Vec4{minX, sheet->greatestPullDistance, minZ, maxZ});
    float shore = 1.0f - sheet->gridShorePerDepth;
    if (shore < kMinShore)
        shore = kMinShore;
    SetPs(device, 234, Vec4{minX, sheet->greatestPullDistance, sheet->gridShorePerDepth, 1.0f / shore});
    SetPs(device, 233, Vec4{Byte(sheet->swellColour[0]), Byte(sheet->swellColour[1]), Byte(sheet->swellColour[2]),
                            Byte(sheet->swellColour[3])});
    SetPs(device, 232, Vec4{Byte(sheet->waterColour[0]), Byte(sheet->waterColour[1]), Byte(sheet->waterColour[2]),
                            Byte(sheet->waterColour[3])});
    Vec4 r = {sheet->rippleSpeed * kTenth, Byte(sheet->waterColour[1]), Byte(sheet->waterColour[2]), Byte(sheet->waterColour[3])};
    SetVs(device, 231, r);
    SetPs(device, 231, r);

    Bind(device, sheet->swellVolume, 0, 0, 0, 0);
    Bind(device, sheet->rippleFrames, 1, 0, 0, 0);
    Bind(device, sheet->waveTexture, 4, 2, 2, 2);
    Bind(device, sheet->holeMask, 5, 0, 0, 0);
    Bind(device, sheet->skyColours, 2, 0, 0, 0);
    Bind(device, sheet->foamTexture, 3, 0, 0, 0);
    D3DDevice_SetTexture(device, 6, g_reflectionTexture, SamplerBit(6));
    SetFetchField(device, 6, 10, 1);
    SetFetchField(device, 6, 13, 1);
    Bind(device, sheet->swellNormals, 9, 0, 0, 0);
    if (sheet->currentFalloff)
        Bind(device, sheet->currentFalloff, 10, 2, 2, 0);
    if (!g_isOnline)
    {
        D3DDevice_SetTexture(device, 16, body->water->surfaceSim->normalMap, SamplerBit(16));
        SetFetchField(device, 16, 10, 6);
        SetFetchField(device, 16, 13, 6);
        device->fetchConstants[16][5] &= ~3u;
        device->dirtyFetchConstants |= SamplerBit(16);
    }

    // The grid's prepass exports its tessellated triangles.
    const int32_t zero = 0;
    const int32_t one = 1;
    if (body->layerEnabled[1])
    {
        device->rasterMode &= ~7u;
        device->dirtyStates |= 0x40;
        D3DDevice_BeginExport(device, 0, sheet->gridIndices, 0);
        D3DDevice_SetShaderConstantB(device, 3, &zero, 1);
        SetExportStream(device, sheet->gridExportStream, 0x4B072402, sheet->grid->vertexCount & 0x7FFFFF);
        device->vertexDeclaration = g_vertexDeclarations[14].declaration;
        device->dirtyStates |= 0x80000;
        D3DDevice_SetVertexShader(device, g_vertexShaders[17]);
        D3DDevice_SetPixelShader(device, g_pixelShaders[1]);
        D3DDevice_SetStreamSource(device, 0, sheet->gridBuffers[0], 0, 36, 1);
        D3DDevice_DrawVertices(device, kPoints, 0, static_cast<uint32_t>(sheet->grid->vertexCount));
        D3DDevice_EndExport(device, 0, sheet->gridIndices, 0);
        D3DDevice_SetStreamSource(device, 0, nullptr, 0, 0, 1);
    }

    // The sheet's prepass exports its 31 by 31 points, with the current's terms while there is one.
    if (body->layerEnabled[0])
    {
        device->rasterMode &= ~7u;
        device->dirtyStates |= 0x40;
        D3DDevice_BeginExport(device, 0, sheet->sheetIndices, 0);
        D3DDevice_SetShaderConstantB(device, 3, &body->hasCurrent, 1);
        if (body->hasCurrent)
        {
            const float reach = body->currentTime / body->currentDuration * body->currentRadius;
            r.z = reach * reach * kFlowScale;
            r.w = static_cast<float>(body->hasCurrent);
            SetVs(device, 227, Vec4{body->currentX, body->currentZ, r.z, r.w});
            float fade = (kFlowFade - reach) * kTenth;
            fade = fade > 1.0f ? 1.0f : (fade >= 0.0f ? fade : 0.0f);
            SetVs(device, 226, Vec4{fade, 1.0f / reach, r.z, r.w});
        }
        else
        {
            r.w = 0.0f;
            SetVs(device, 227, r);
            SetVs(device, 226, Vec4{-1.0f, 1.0f, r.z, 0.0f});
        }
        r.x = 1.0f - sheet->screenMargin;
        r.y = sheet->screenMargin * kHalf;
        SetVs(device, 225, r);
        SetExportStream(device, sheet->sheetExportStream, 0x4B072602, kSheetPoints);
        device->vertexDeclaration = g_vertexDeclarations[13].declaration;
        device->dirtyStates |= 0x80000;
        D3DDevice_SetVertexShader(device, g_vertexShaders[16]);
        D3DDevice_SetPixelShader(device, g_pixelShaders[1]);
        D3DDevice_SetStreamSource(device, 0, sheet->sheetVertices, 0, 48, 1);
        D3DDevice_DrawVertices(device, kPoints, 0, kSheetPoints);
        D3DDevice_EndExport(device, 0, sheet->sheetIndices, 0);
        D3DDevice_SetStreamSource(device, 0, nullptr, 0, 0, 1);
    }

    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x60u;
    device->dirtyStates |= 0x20800;
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    D3DDevice_SetSrcBlend(device, 1);
    D3DDevice_SetDestBlend(device, 0);
    D3DDevice_SetSrcBlendAlpha(device, 1);
    D3DDevice_SetDestBlendAlpha(device, 1);
    D3DDevice_SetBlendOpAlpha(device, 0);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetTessellation(device);
    SetSceneSampler(device, 7, PostProcess_GetCurrentViewportCopy(0));
    SetSceneSampler(device, 8, PostProcess_GetViewportDepth());

    const int32_t lit = sheet->foamStrength > 0.0f;
    const int32_t rippled = sheet->rippleHeight > 0.0f;
    int32_t cameras = 0;
    for (Camera* const slotCamera : g_viewportCameras)
    {
        if (slotCamera)
            ++cameras;
    }
    const int32_t two = cameras >= 2;
    const bool single = Display_GetTileCount() == 1;
    D3DDevice_SetBoolConstants(device, 4, &lit, 1);
    D3DDevice_SetBoolConstants(device, 5, &rippled, 1);
    D3DDevice_SetBoolConstants(device, 6, &two, 1);
    D3DPixelShader* pixelShader = sheet->pixelShader;
    if (!sheet->usesOwnPixelShader)
    {
        pixelShader = static_cast<uint8_t>(TextureAsset_GetFrameCount(sheet->rippleFrames)) > 1 ? g_pixelShaders[39]
                                                                                    : g_pixelShaders[37];
    }
    D3DDevice_SetPixelShader(device, pixelShader);
    LevelWaterSurfaceSim_SetAreaConstants(body->water->surfaceSim, device);
    const int32_t live = g_isOnline == 0;
    D3DDevice_SetBoolConstants(device, 1, &live, 1);
    D3DDevice_SetShaderConstantB(device, 0, &live, 1);
    if (sheet->usesOwnPixelShader)
    {
        for (int32_t i = 0; i < sheet->extraTextureCount; ++i)
            Bind(device, sheet->extraTextures[i], 6 + i, 0, 0, 0);
    }

    // Each turn's two rows go in constants 228 and 229, the next pair two lower.
    if (sheet->usesOwnVertexShader)
    {
        D3DDevice_SetVertexShader(device, sheet->vertexShader);
        for (int32_t i = 0; i < sheet->activeTurnCount; ++i)
        {
            const float* const turn = sheet->turns[i];
            const double angle = static_cast<double>(turn[2] * time * kDegToRad);
            const float c = static_cast<float>(std::cos(angle));
            const float s = static_cast<float>(std::sin(angle));
            SetVs(device, 228 - 2 * i, Vec4{c, -s, time * turn[0], r.w});
            r = Vec4{s, c, turn[1] * time, r.w};
            SetVs(device, 229 - 2 * i, r);
        }
    }

    // The Xbox draws the water in the screen's two halves, and the pixel shader reads nothing from the other one.
    // The port has the whole picture, so only a split screen still needs them.
    const auto draw = [&](uint32_t primitive, uint32_t first, uint32_t count) {
        if (single || !two)
        {
            D3DDevice_SetPredication(device, 0);
            SetPs(device, 222, Vec4{0.0f, 0.0f, 0.0f, 1.0f});
            D3DDevice_DrawIndexedTessellatedVertices(device, primitive, 0, first, count);
            return;
        }
        const float base = viewport ? 2.0f : 0.0f;
        D3DDevice_SetPredication(device, 3);
        D3DDevice_SetBoolConstants(device, 0, &one, 1);
        SetPs(device, 222, Vec4{0.0f, 0.0f, base + 1.0f, 0.0f});
        D3DDevice_DrawIndexedTessellatedVertices(device, primitive, 0, first, count);
        D3DDevice_SetPredication(device, 0xC);
        D3DDevice_SetBoolConstants(device, 0, &zero, 1);
        SetPs(device, 222, Vec4{0.0f, 0.0f, base + 2.0f, 0.0f});
        D3DDevice_DrawIndexedTessellatedVertices(device, primitive, 0, first, count);
    };
    if (body->layerEnabled[1])
    {
        D3DDevice_SetBoolConstants(device, 2, &zero, 1);
        D3DDevice_SetBoolConstants(device, 3, &zero, 1);
        r.x = body->layers[1].height;
        SetVs(device, 230, r);
        D3DDevice_SetVertexShader(device, sheet->usesOwnVertexShader ? sheet->vertexShader : g_vertexShaders[18]);
        device->vertexDeclaration = g_vertexDeclarations[14].declaration;
        device->dirtyStates |= 0x80000;
        D3DDevice_SetIndices(device, sheet->gridIndices);
        SetTessellation(device);
        for (int32_t i = 0; i < sheet->gridBufferCount; ++i)
        {
            const LevelWaterGridRange& range = CaffAt<const LevelWaterGridRange>(sheet->grid->ranges)[i];
            if (!range.indexCount)
                continue;
            D3DDevice_SetStreamSource(device, 0, sheet->gridBuffers[i], 0, 36, 1);
            draw(0x11, range.firstIndex, range.indexCount);
        }
    }

    if (body->layerEnabled[0])
    {
        const int32_t flat = sheet->hasNoHoles == 0;
        D3DDevice_SetBoolConstants(device, 2, &flat, 1);
        D3DDevice_SetBoolConstants(device, 3, &body->hasCurrent, 1);
        float sheetShore = 1.0f - sheet->sheetShorePerDepth;
        if (!(sheetShore >= kMinShore))
            sheetShore = kMinShore;
        r.z = sheet->sheetShorePerDepth;
        r.w = 1.0f / sheetShore;
        SetPs(device, 234, r);
        if (body->hasCurrent && sheet->currentFalloff)
        {
            const float left = body->currentTime / body->currentDuration;
            const float spread = 1.0f / (left * body->currentRadius + 1.0f);
            const Vec4 centre = {body->currentX, body->currentZ, spread, LevelWaterBody_GetRippleCycleShare(body)};
            SetVs(device, 228, centre);
            SetPs(device, 228, centre);
            const float strength = LevelWaterBody_GetCurrentStrength(body);
            const auto width = static_cast<float>(TextureRecord_GetWidth(reinterpret_cast<const TextureRecord*>(sheet->currentFalloff)));
            const float share = strength / body->currentStrength;
            const float reach = left * body->currentRadius;
            r.w = width * share / (reach + 1.0f);
            const Vec4 flow = {strength, share, reach, r.w};
            SetVs(device, 227, flow);
            SetPs(device, 227, flow);
            r.y = sheet->unk1F4;
            r.z = sheet->unk1FC;
            SetPs(device, 226, Vec4{sheet->unk1F8, r.y, r.z, r.w});
        }
        r.x = body->layers[0].height;
        SetVs(device, 230, r);
        D3DVertexShader* vertexShader = sheet->vertexShader;
        if (!sheet->usesOwnVertexShader)
        {
            const bool shore2 = static_cast<uint8_t>(TextureAsset_GetFrameCount(sheet->rippleFrames)) > 1;
            vertexShader = g_vertexShaders[shore2 ? 15 : 14];
        }
        D3DDevice_SetVertexShader(device, vertexShader);
        device->vertexDeclaration = g_vertexDeclarations[13].declaration;
        device->dirtyStates |= 0x80000;
        D3DDevice_SetStreamSource(device, 0, sheet->sheetVertices, 0, 48, 1);
        D3DDevice_SetIndices(device, sheet->sheetIndices);
        draw(0x12, 0, kSheetPoints);
    }

    D3DDevice_SetPredication(device, 0);
    device->rasterMode &= ~0x7F8u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetAlphaBlendEnable(device, 0);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    sheet->hasDrawn = 1;
}
