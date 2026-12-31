#include "game/volume_clouds.h"

#include <cmath>
#include <cstring>
#include <initializer_list>

#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/xmem.h"
#include "game/asset_handlers.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/global_shaders.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/post_process.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

namespace
{
constexpr uint32_t kColorFormat = 0x18280186;
constexpr uint32_t kDepthFormat = 0x1A220197;
constexpr uint32_t kLockFlags = 0x3000000;

// word_82D9A3C0: a float2 position.
constexpr D3DVertexElement kPosition2Elements[] = {
    {0, 0, 0x2C23A5, 0, 0, 0, 0},
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0}, // D3DDECL_END
};

// word_82D9A22C: a float3 position and a float2 texcoord.
constexpr D3DVertexElement kCubeElements[] = {
    {0, 0, 0x2A23B9, 0, 0, 0, 0},
    {0, 0xC, 0x2C23A5, 0, 5, 0, 0},
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0}, // D3DDECL_END
};

struct CubeVertex
{
    float x, y, z;
    float u, v;
};

// dword_82106F68: a cube from -1 to 1, four corners a face.
constexpr CubeVertex kCubeVertices[24] = {
    {-1, 1, 1, 0, 0},   {1, 1, 1, 1, 0},    {1, -1, 1, 1, 1},   {-1, -1, 1, 0, 1},
    {1, 1, -1, 0, 0},   {-1, 1, -1, 1, 0},  {-1, -1, -1, 1, 1}, {1, -1, -1, 0, 1},
    {-1, 1, -1, 0, 0},  {-1, 1, 1, 1, 0},   {-1, -1, 1, 1, 1},  {-1, -1, -1, 0, 1},
    {1, 1, 1, 0, 0},    {1, 1, -1, 1, 0},   {1, -1, -1, 1, 1},  {1, -1, 1, 0, 1},
    {-1, 1, -1, 0, 0},  {1, 1, -1, 1, 0},   {1, 1, 1, 1, 1},    {-1, 1, 1, 0, 1},
    {1, -1, -1, 0, 0},  {-1, -1, -1, 1, 0}, {-1, -1, 1, 1, 1},  {1, -1, 1, 0, 1},
};
static_assert(sizeof(kCubeVertices) == 0x1E0);

// The game's inlined random number: an LCG step, its low 23 bits as a float in [0, 1).
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const uint32_t bits = (g_randomSeed & 0x7FFFFF) | 0x3F800000;
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value - 1.0f;
}

float RandomBetween(float low, float high)
{
    return (high - low) * RandomUnit() + low;
}

D3DVertexShader* LoadVertexShader(const AssetId* id)
{
    void* const asset = Asset_Get(id, 0);
    D3DVertexShader* const shader = D3DDevice_CreateVertexShader(asset);
    Asset_Release(asset);
    return shader;
}

D3DPixelShader* LoadPixelShader(const AssetId* id)
{
    void* const asset = Asset_Get(id, 0);
    D3DPixelShader* const shader = D3DDevice_CreatePixelShader(asset);
    Asset_Release(asset);
    return shader;
}

// Inlined on the Xbox: a command buffer header and its 128 KB, or null if either allocation fails.
VolumeCloudsCommandBuffer* CreateCommandBuffer()
{
    auto* const buffer = static_cast<VolumeCloudsCommandBuffer*>(XMemAlloc(sizeof(VolumeCloudsCommandBuffer), 0x64800000));
    if (!buffer)
        return nullptr;
    void* const data = XMemAlloc(0x20000, 0x85800000);
    if (!data)
    {
        XMemFree(buffer, 0x24800000);
        return nullptr;
    }
    buffer->memory = data;
    buffer->magic = 0x500009;
    buffer->references = 1;
    buffer->baseFlush = 0xFFFF0000;
    buffer->memorySize = 0x20000;
    return buffer;
}

// Sets VolumeClouds up the first time, then takes its lock. The Xbox prints a warning each time it has to wait.
void Lock(VolumeClouds* clouds)
{
    if (!clouds->isReady)
        VolumeClouds_Init(clouds);
    while (*static_cast<volatile uint8_t*>(&clouds->isLocked))
    {
    }
    clouds->isLocked = 1;
}

// The list's entry for the id, or a new one with no value at its end.
VolumeCloudsTextureEntry* FindOrAddEntry(VolumeCloudsTextureEntry** list, const AssetId* id, bool* added)
{
    VolumeCloudsTextureEntry** link = list;
    for (; *link; link = &(*link)->next)
    {
        if (Movie_SameAsset(*link, id))
        {
            *added = false;
            return *link;
        }
    }
    auto* const entry = static_cast<VolumeCloudsTextureEntry*>(Mem_Alloc(sizeof(VolumeCloudsTextureEntry)));
    *link = entry;
    entry->next = nullptr;
    entry->textureId = *id;
    *added = true;
    return entry;
}

// The asset's D3DX texture, made from its file image the first time.
D3DTexture* CachedD3DXTexture(VolumeCloudsTextureEntry** list, const AssetId* id)
{
    bool added;
    VolumeCloudsTextureEntry* const entry = FindOrAddEntry(list, id, &added);
    if (added)
    {
        void* const asset = Asset_Get(id, 0);
        D3DTexture* texture = nullptr;
        D3DXCreateVolumeTextureFromFileInMemory(g_device, asset, Asset_GetSize(asset), &texture);
        entry->texture = texture;
        Asset_Release(asset);
    }
    return static_cast<D3DTexture*>(entry->texture);
}

void* LockBuffer(D3DVertexBuffer* buffer)
{
    const uint32_t base = Caff_Address(buffer->data);
    return D3DResource_Lock(buffer, 10, 0, base, 0, base, buffer->size, 0, kLockFlags);
}

void UnlockBuffer(D3DVertexBuffer* buffer)
{
    D3DResource_Unlock(buffer, Caff_Address(buffer->data), 0);
}

constexpr uint32_t kRectList = 8;
constexpr uint32_t kQuadList = 13;
constexpr float kQuad[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};                // unk_82D9A3A0
constexpr float kScreenRect[3][2] = {{-1, 1}, {1, 1}, {-1, -1}};                    // unk_82D9A370
constexpr float kWideRect[3][2] = {{-1.1f, 1.1f}, {1.1f, 1.1f}, {-1.1f, -1.1f}};    // unk_82D9A388
constexpr float kShadowDefaults[2] = {3.1f, 0.25f}; // flt_82D9A3DC and flt_82D9A3E0, never written

uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

// Sets the sampler's three 3-bit address fields in fetch word 0 to 2, dirtying it after each.
void SetClampAddress(D3DDevice* device, uint32_t sampler)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~0x1C00u) | (2u << 10);
    device->dirtyFetchConstants |= SamplerBit(sampler);
    fetch = (fetch & ~0xE000u) | (2u << 13);
    device->dirtyFetchConstants |= SamplerBit(sampler);
    fetch = (fetch & ~0x70000u) | (2u << 16);
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

// colourWriteMask, with colourWriteMasks's low 4 bits following it while renderTarget is set.
void SetColourWriteEnable(D3DDevice* device, uint32_t value)
{
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | ((device->renderTarget ? value : 0) & 0xF);
    device->dirtyStates |= 1ull << 37;
}

// One cloud's shadow quad: vertex constants 192 to 195 hold the transform's columns, its half sizes, then 1 / range
// and its negative; pixel constant 192 holds the four floats given.
void DrawShadow(D3DDevice* device, const Matrix44& m, float halfX, float halfZ, const float (&shade)[4],
                D3DTexture* texture, float range)
{
    const float inverse = 1.0f / range;
    const float constants[16] = {m.r[0].x, m.r[1].x, m.r[2].x, m.r[3].x, m.r[0].y, m.r[1].y, m.r[2].y, m.r[3].y,
                                 m.r[0].z, m.r[1].z, m.r[2].z, m.r[3].z, halfX,    halfZ,    inverse,  inverse * -1.0f};
    D3DDevice_SetVertexShaderConstantF(device, 192, constants, 4, 0x8000);
    for (int i = 0; i < 4; ++i)
        device->pixelConstant192[i] = shade[i];
    device->dirtyPixelConstants |= 0x8000;
    D3DDevice_SetTexture(device, 0, texture, SamplerBit(0));
    D3DDevice_DrawVerticesUP(device, kQuadList, 4, kQuad, 8);
}
} // namespace

// 0x8232FEB8. Makes the targets, shaders, cube and command buffers the clouds draw with, then sets the colour white.
void VolumeClouds_Init(VolumeClouds* clouds)
{
    clouds->isLocked = 1;
    D3DSurfaceParameters parameters{0x7D0, 0xFFFFFFFF, 0};
    clouds->colorSurface = D3DDevice_CreateSurface(320, 180, kColorFormat, 0, &parameters);
    parameters.base = 0x7F0;
    clouds->shadowSurface = D3DDevice_CreateSurface(128, 128, kColorFormat, 0, &parameters);
    parameters.base = 0x7A0;
    parameters.hierarchicalZBase = 0xD98;
    clouds->depthSurface = D3DDevice_CreateSurface(320, 180, kDepthFormat, 0, &parameters);

    D3DTexture header;
    uint32_t baseSize = 0;
    std::memcpy(clouds->colorTexture, PostProcess_LargeBufferTexture(&header, 320, 180, kColorFormat, 0, &baseSize),
                sizeof(clouds->colorTexture));
    std::memcpy(clouds->depthTexture, PostProcess_LargeBufferTexture(&header, 320, 180, kDepthFormat, baseSize, &baseSize),
                sizeof(clouds->depthTexture));
    clouds->shadowTexture = D3DDevice_CreateTexture(128, 128, 1, 1, 0, kColorFormat, 0, 3);

    AssetId ids[14];
    NamedAssets_Find("fxVolumeCloudsHullVertexShader", &ids[0]);
    NamedAssets_Find("fxVolumeCloudsTessellatedHullVertexShader", &ids[1]);
    NamedAssets_Find("fxVolumeCloudsInitVertexShader", &ids[2]);
    NamedAssets_Find("fxVolumeCloudsInitPixelShader", &ids[3]);
    NamedAssets_Find("fxVolumeCloudsRenderVertexShader", &ids[4]);
    NamedAssets_Find("fxVolumeCloudsRenderPixelShader", &ids[5]);
    NamedAssets_Find("fxVolumeCloudsDialatePixelShader", &ids[6]);
    NamedAssets_Find("fxVolumeCloudsBlurPixelShader", &ids[7]);
    NamedAssets_Find("fxVolumeCloudsBlendPixelShader", &ids[8]);
    NamedAssets_Find("fxVolumeCloudsShadowVertexShader", &ids[9]);
    NamedAssets_Find("fxVolumeCloudsShadowPixelShader", &ids[10]);
    NamedAssets_Find("fxVolumeCloudsShadowBlendVertexShader", &ids[11]);
    NamedAssets_Find("fxVolumeCloudsShadowBlendPixelShader", &ids[12]);
    NamedAssets_Find("fxVolumeCloudsCloudShapeNormalMap", &ids[13]);
    clouds->hullVertexShader = LoadVertexShader(&ids[0]);
    clouds->tessellatedHullVertexShader = LoadVertexShader(&ids[1]);
    clouds->initVertexShader = LoadVertexShader(&ids[2]);
    clouds->initPixelShader = LoadPixelShader(&ids[3]);
    clouds->renderVertexShader = LoadVertexShader(&ids[4]);
    clouds->renderPixelShader = LoadPixelShader(&ids[5]);
    clouds->dilatePixelShader = LoadPixelShader(&ids[6]);
    clouds->blurPixelShader = LoadPixelShader(&ids[7]);
    clouds->blendPixelShader = LoadPixelShader(&ids[8]);
    clouds->shadowVertexShader = LoadVertexShader(&ids[9]);
    clouds->shadowPixelShader = LoadPixelShader(&ids[10]);
    clouds->shadowBlendVertexShader = LoadVertexShader(&ids[11]);
    clouds->shadowBlendPixelShader = LoadPixelShader(&ids[12]);

    uint32_t strides[1] = {8};
    D3DVertexDeclaration* declaration = D3DDevice_CreateVertexDeclaration(kPosition2Elements);
    D3DVertexShader_Bind(clouds->initVertexShader, declaration, strides);
    D3DVertexShader_Bind(clouds->shadowVertexShader, declaration, strides);
    D3DVertexShader_Bind(clouds->shadowBlendVertexShader, declaration, strides);
    D3DResource_Release(declaration);
    strides[0] = sizeof(CubeVertex);
    declaration = D3DDevice_CreateVertexDeclaration(kCubeElements);
    D3DVertexShader_Bind(clouds->hullVertexShader, declaration, strides);
    D3DVertexShader_Bind(clouds->tessellatedHullVertexShader, declaration, strides);
    D3DVertexShader_Bind(clouds->renderVertexShader, declaration, strides);
    D3DResource_Release(declaration);

    clouds->cubeVertices = D3DDevice_CreateVertexBuffer(sizeof(kCubeVertices), 0, 0);
    std::memcpy(LockBuffer(clouds->cubeVertices), kCubeVertices, sizeof(kCubeVertices));
    UnlockBuffer(clouds->cubeVertices);

    for (VolumeCloudsCommandBuffer*& buffer : clouds->commandBuffers)
        buffer = CreateCommandBuffer();
    clouds->shadowFrames[0] = -1;
    clouds->shadowFrames[1] = -1;
    clouds->currentCommands = nullptr;
    clouds->unk108 = 0;
    clouds->nextShadowBuffer = 0;
    clouds->shadowFrames[2] = -1;
    const float* const viewport = g_device->viewport;
    clouds->viewport.x = static_cast<uint32_t>(static_cast<int64_t>(viewport[0]));
    clouds->viewport.y = static_cast<uint32_t>(static_cast<int64_t>(viewport[1]));
    clouds->viewport.width = static_cast<uint32_t>(static_cast<int64_t>(viewport[2]));
    clouds->viewport.height = static_cast<uint32_t>(static_cast<int64_t>(viewport[3]));
    clouds->viewport.minZ = viewport[4];
    clouds->viewport.maxZ = viewport[5];
    clouds->blendSurface = g_tileColourTarget;
    clouds->blendDepthSurface = g_tileDepthTarget;
    clouds->screenSurface = g_screenColourTarget;
    clouds->screenDepthSurface = g_screenDepthTarget;
    clouds->clouds = nullptr;
    clouds->scriptClouds = nullptr;
    clouds->cloudTextures = nullptr;
    clouds->secondCloudTextures = nullptr;
    clouds->textureAssets = nullptr;
    clouds->shapeNormalMap = static_cast<TextureAsset*>(Asset_Get(&ids[13], 0));
    clouds->isReady = 1;
    clouds->shadowRange = 600.0f;
    clouds->frameCount = 0;
    clouds->hasShadowSettings = 0;
    clouds->isLocked = 0;
    clouds->color = Vec4{1.0f, 1.0f, 1.0f, 1.0f};
}

// 0x82330CB0. The texture asset's D3D texture, getting the asset the first time.
D3DTexture* VolumeClouds_GetCachedTexture(VolumeClouds* clouds, const AssetId* id)
{
    bool added;
    VolumeCloudsTextureEntry* const entry = FindOrAddEntry(&clouds->textureAssets, id, &added);
    if (added)
        entry->texture = Asset_Get(id, 0);
    D3DTexture* texture = nullptr;
    TextureResource_D3DTexture(static_cast<const TextureAsset*>(entry->texture), &texture);
    return texture;
}

// 0x82330BE8. The clouds' second D3DX textures, cached apart from the first.
D3DTexture* VolumeClouds_GetSecondTexture(VolumeClouds* clouds, const AssetId* id)
{
    return CachedD3DXTexture(&clouds->secondCloudTextures, id);
}

// 0x8232F900. Adds a box-sized cloud at the end of the list, with a random offset and a random value in f10 to f11.
VolumeCloud* VolumeClouds_AddCloud(VolumeClouds* clouds, const AssetId* id, const AssetId* secondId,
                                        const AssetId* shadowId, const Matrix44* transform, float f1, float f2, float f3,
                                        float f4, float f5, float f6, float f7, float f8, float f9, float f10,
                                        float f11, float f12)
{
    Lock(clouds);
    auto* const cloud = static_cast<VolumeCloud*>(Mem_Alloc(sizeof(VolumeCloud)));
    cloud->transform = *transform;
    cloud->centreX = f5;
    cloud->centreZ = f6;
    cloud->rangeX = f7;
    cloud->rangeZ = f8;
    cloud->sizeLength = std::sqrt(f1 * f1 + f2 * f2 + f3 * f3);
    cloud->unk88 = f4;
    cloud->fade = 0.0f;
    cloud->halfSize[0] = f1 * 0.5f;
    cloud->halfSize[1] = f2 * 0.5f;
    cloud->halfSize[2] = f3 * 0.5f;
    cloud->texture = CachedD3DXTexture(&clouds->cloudTextures, id);
    cloud->secondTexture = secondId ? VolumeClouds_GetSecondTexture(clouds, secondId) : nullptr;
    cloud->shadowTexture = shadowId ? VolumeClouds_GetCachedTexture(clouds, shadowId) : nullptr;
    cloud->normalTexture = nullptr;
    if (clouds->shapeNormalMap)
        TextureResource_D3DTexture(clouds->shapeNormalMap, &cloud->normalTexture);
    cloud->driftY = 0.0f;
    cloud->driftX = RandomBetween(-f9, f9);
    cloud->driftRange = f9;
    cloud->driftZ = RandomBetween(-f9, f9);
    cloud->lifeMin = f10;
    cloud->next = nullptr;
    cloud->lifeMax = f11;
    cloud->lastMoveTime = f12;
    cloud->startTime = f12;
    cloud->life = RandomBetween(f10, f11);
    for (D3DVertexBuffer*& buffer : cloud->vertexBuffers)
        buffer = D3DDevice_CreateVertexBuffer(2560, 512, 0);
    VolumeCloud** link = &clouds->clouds;
    while (*link)
        link = &(*link)->next;
    *link = cloud;
    clouds->isLocked = 0;
    return cloud;
}

// 0x8232FCA0. Adds a flat cloud at the front of the list, with a random offset and a random value in f8 to f9.
VolumeCloudsFlatCloud* VolumeClouds_AddFlatCloud(VolumeClouds* clouds, const AssetId* id,
                                                      const Matrix44* transform, float f1, float f2, float f3,
                                                      float f4, float f5, float f6, float f7, float f8, float f9,
                                                      float f10)
{
    Lock(clouds);
    auto* const cloud = static_cast<VolumeCloudsFlatCloud*>(Mem_Alloc(sizeof(VolumeCloudsFlatCloud)));
    cloud->transform = *transform;
    cloud->startArea[0] = f3;
    cloud->startArea[1] = f4;
    cloud->startArea[2] = f5;
    cloud->startArea[3] = f6;
    cloud->halfWidth = f1 * 0.5f;
    cloud->halfHeight = f2 * 0.5f;
    cloud->fade = 0.0f;
    cloud->shadowTexture = id ? VolumeClouds_GetCachedTexture(clouds, id) : nullptr;
    cloud->driftY = 0.0f;
    cloud->driftX = RandomBetween(-f7, f7);
    cloud->driftRange = f7;
    cloud->driftZ = RandomBetween(-f7, f7);
    cloud->lifeMin = f8;
    cloud->lifeMax = f9;
    cloud->lastMoveTime = f10;
    cloud->startTime = f10;
    cloud->life = RandomBetween(f8, f9);
    cloud->next = clouds->scriptClouds;
    clouds->scriptClouds = cloud;
    clouds->isLocked = 0;
    return cloud;
}

// 0x82330A80. Starts the flat cloud over: faded out, a new life in lifeMin to lifeMax, and a new place and drift.
void VolumeCloudsFlatCloud_Restart(VolumeCloudsFlatCloud* cloud, float time)
{
    cloud->fade = 0.0f;
    cloud->life = RandomBetween(cloud->lifeMin, cloud->lifeMax);
    cloud->lastMoveTime = time;
    cloud->startTime = time;
    const float rangeX = cloud->startArea[2];
    cloud->transform.r[3].x = (rangeX - -rangeX) * RandomUnit() + cloud->startArea[0] + -rangeX;
    const float rangeZ = cloud->startArea[3];
    cloud->transform.r[3].z = (rangeZ - -rangeZ) * RandomUnit() + cloud->startArea[1] + -rangeZ;
    cloud->driftX = RandomBetween(-cloud->driftRange, cloud->driftRange);
    cloud->driftZ = RandomBetween(-cloud->driftRange, cloud->driftRange);
}

// 0x82330D70. Records this frame's cloud shadows: each cloud's shadow into shadowTexture, blurred, then blended over
// the screen from its depth, into the next of the command buffers at commandBuffers[3].
void VolumeClouds_Render(D3DDevice* device, VolumeClouds* clouds, const Matrix44* view, const Matrix44* projection)
{
    if (!clouds->isReady || (!clouds->clouds && !clouds->scriptClouds))
        return;
    const uint32_t tiles = Display_GetTileCount();
    D3DDevice_BeginCommandBuffer(device, reinterpret_cast<RenderCommandBuffer*>(clouds->commandBuffers[3 + clouds->nextShadowBuffer]), 17, nullptr,
                       g_screenTiles, tiles);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    device->depthStencil |= 0x70u;
    device->dirtyStates |= 0x20800;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSrcBlend(device, 1);
    D3DDevice_SetDestBlend(device, 1);
    for (uint32_t sampler = 0; sampler < 3; ++sampler)
        SetClampAddress(device, sampler);
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetCommandBufferPredication(device, 2, 0);

    const D3DViewport shadowPort{0, 0, 128, 128, 1.0f, 0.0f};
    D3DDevice_SetRenderTarget(device, 0, clouds->shadowSurface);
    D3DDevice_SetDepthStencilSurface(device, nullptr);
    D3DDevice_SetViewport(device, &shadowPort);
    D3DDevice_Clear(device, 0, nullptr, 1, 0, 1.0f, 0, false);
    D3DDevice_SetVertexShader(device, clouds->shadowVertexShader);
    D3DDevice_SetPixelShader(device, clouds->shadowPixelShader);
    for (const VolumeCloud* cloud = clouds->clouds; cloud; cloud = cloud->next)
    {
        if (cloud->shadowTexture)
        {
            const float shade[4] = {cloud->fade, cloud->life, cloud->lifeMin, cloud->lifeMax};
            DrawShadow(device, cloud->transform, cloud->halfSize[0], cloud->halfSize[2], shade, cloud->shadowTexture, clouds->shadowRange);
        }
    }
    for (const VolumeCloudsFlatCloud* cloud = clouds->scriptClouds; cloud; cloud = cloud->next)
    {
        if (cloud->shadowTexture)
        {
            const float shade[4] = {cloud->fade, cloud->life, cloud->lifeMin, cloud->lifeMax};
            DrawShadow(device, cloud->transform, cloud->halfWidth, cloud->halfHeight, shade, cloud->shadowTexture, clouds->shadowRange);
        }
    }
    D3DDevice_Resolve(device, 0, nullptr, clouds->shadowTexture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    D3DDevice_SetAlphaBlendEnable(device, 0);
    D3DDevice_SetVertexShader(device, clouds->initVertexShader);
    D3DDevice_SetPixelShader(device, clouds->blurPixelShader);
    D3DDevice_SetTexture(device, 0, clouds->shadowTexture, SamplerBit(0));
    D3DDevice_DrawVerticesUP(device, kRectList, 3, kScreenRect, 8);
    D3DDevice_Resolve(device, 0, nullptr, clouds->shadowTexture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    D3DDevice_SetCommandBufferPredication(device, 0x2AAAAAAA, 0);
    if (clouds->blendSurface != g_tileColourTarget) // the picture has another size since VolumeClouds_Init
    {
        clouds->blendSurface = g_tileColourTarget;
        clouds->blendDepthSurface = g_tileDepthTarget;
        clouds->screenSurface = g_screenColourTarget;
        clouds->screenDepthSurface = g_screenDepthTarget;
        clouds->viewport = {0, 0, g_displaySettings.width, g_displaySettings.height, clouds->viewport.minZ,
                            clouds->viewport.maxZ};
    }
    D3DDevice_SetRenderTarget(device, 0, clouds->blendSurface);
    D3DDevice_SetDepthStencilSurface(device, clouds->blendDepthSurface);
    D3DDevice_SetViewport(device, &clouds->viewport);
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    SetColourWriteEnable(device, 7);
    const Matrix44& p = *projection;
    const Matrix44& v = *view;
    const bool custom = clouds->hasShadowSettings != 0;
    const float constants[28] = {
        p.r[2].z, -p.r[3].z, -p.r[2].w, p.r[3].w,
        1.0f / p.r[0].x, 1.0f / p.r[1].y, custom ? clouds->shadowStrength : kShadowDefaults[0],
        custom ? clouds->darkestShadow : kShadowDefaults[1],
        v.r[0].x, v.r[0].y, v.r[0].z, -(v.r[3].x * v.r[0].x + (v.r[3].z * v.r[0].z + v.r[3].y * v.r[0].y)),
        v.r[1].x, v.r[1].y, v.r[1].z, -(v.r[1].z * v.r[3].z + (v.r[1].x * v.r[3].x + v.r[1].y * v.r[3].y)),
        v.r[2].x, v.r[2].y, v.r[2].z, -(v.r[2].z * v.r[3].z + (v.r[2].x * v.r[3].x + v.r[2].y * v.r[3].y)),
        clouds->shadowRange, 0.5f / clouds->shadowRange, 0.0f, 0.0f,
        p.r[3].w - p.r[3].z, p.r[2].z - p.r[2].w, -p.r[3].w, p.r[2].w,
    };
    D3DDevice_SetPixelShaderConstantF(device, 192, constants, 7, 0xC000);
    D3DDevice_SetVertexShader(device, clouds->shadowBlendVertexShader);
    D3DDevice_SetPixelShader(device, clouds->shadowBlendPixelShader);
    D3DDevice_SetTexture(device, 0, PostProcess_GetViewportDepth(), SamplerBit(0));
    D3DDevice_SetTexture(device, 1, clouds->shadowTexture, SamplerBit(1));
    D3DDevice_DrawVerticesUP(device, kRectList, 3, kWideRect, 8);
    SetColourWriteEnable(device, 15);
    D3DDevice_EndCommandBuffer(device);

    clouds->shadowFrames[clouds->nextShadowBuffer] = clouds->frameCount + 1;
    if (static_cast<uint32_t>(++clouds->nextShadowBuffer) > 2)
        clouds->nextShadowBuffer = 0;
}

// 0x8232F7C8. Under the clouds' lock, the flat clouds drift and fade in and out over their first and last 10 seconds,
// starting over once their life is up; then the shadows are recorded. The Xbox prints a warning while it waits.
void VolumeClouds_UpdateAndRender(D3DDevice* device, GameWorld* world, const Matrix44* view,
                                  const Matrix44* projection)
{
    VolumeClouds* const clouds = &world->volumeClouds;
    while (*static_cast<volatile uint8_t*>(&clouds->isLocked))
    {
    }
    clouds->isLocked = 1;
    const float time = world->clock.time;
    if (clouds->isReady)
    {
        for (VolumeCloudsFlatCloud* cloud = clouds->scriptClouds; cloud; cloud = cloud->next)
        {
            const float age = time - cloud->startTime;
            const float step = time - cloud->lastMoveTime;
            cloud->lastMoveTime = time;
            const float left = cloud->life - age;
            if (!(left >= 10.0f))
            {
                if (!(age <= cloud->life))
                {
                    VolumeCloudsFlatCloud_Restart(cloud, time);
                    continue;
                }
                cloud->fade = left * 0.1f;
            }
            else if (!(cloud->fade >= 1.0f))
            {
                cloud->fade = age * 0.1f;
                if (!(cloud->fade <= 1.0f))
                    cloud->fade = 1.0f;
            }
            cloud->transform.r[3].x = cloud->driftX * step + cloud->transform.r[3].x;
            cloud->transform.r[3].z = cloud->driftZ * step + cloud->transform.r[3].z;
        }
        VolumeClouds_Render(device, clouds, view, projection);
    }
    clouds->isLocked = 0;
}

namespace
{
void FreeTextureList(VolumeCloudsTextureEntry* entry, bool clear)
{
    while (entry)
    {
        VolumeCloudsTextureEntry* const next = entry->next;
        if (entry->texture)
        {
            Resource_UnbindAndRelease(reinterpret_cast<D3DTexture**>(&entry->texture));
            if (clear)
                entry->texture = nullptr;
        }
        Mem_Free(entry);
        entry = next;
    }
}
} // namespace

// 0x823306A8. Waits while isLocked is held; the Xbox prints a warning on each pass.
void VolumeClouds_Shutdown(VolumeClouds* clouds)
{
    while (*static_cast<volatile uint8_t*>(&clouds->isLocked))
    {
    }
    clouds->isLocked = 1;
    if (!clouds->isReady)
    {
        clouds->isLocked = 0;
        return;
    }
    for (D3DVertexShader** shader : {&clouds->hullVertexShader, &clouds->tessellatedHullVertexShader, &clouds->initVertexShader})
    {
        if (*shader)
            Resource_UnbindVertexShaderAndRelease(shader);
    }
    if (clouds->initPixelShader)
        Resource_UnbindPixelShaderAndRelease(&clouds->initPixelShader);
    if (clouds->renderVertexShader)
        Resource_UnbindVertexShaderAndRelease(&clouds->renderVertexShader);
    for (D3DPixelShader** shader : {&clouds->renderPixelShader, &clouds->dilatePixelShader, &clouds->blurPixelShader, &clouds->blendPixelShader})
    {
        if (*shader)
            Resource_UnbindPixelShaderAndRelease(shader);
    }
    if (clouds->shadowVertexShader)
        Resource_UnbindVertexShaderAndRelease(&clouds->shadowVertexShader);
    if (clouds->shadowPixelShader)
        Resource_UnbindPixelShaderAndRelease(&clouds->shadowPixelShader);
    if (clouds->shadowBlendVertexShader)
        Resource_UnbindVertexShaderAndRelease(&clouds->shadowBlendVertexShader);
    if (clouds->shadowBlendPixelShader)
        Resource_UnbindPixelShaderAndRelease(&clouds->shadowBlendPixelShader);
    for (void** resource : {reinterpret_cast<void**>(&clouds->cubeVertices), reinterpret_cast<void**>(&clouds->colorSurface),
                            reinterpret_cast<void**>(&clouds->depthSurface), reinterpret_cast<void**>(&clouds->shadowSurface)})
    {
        if (*resource)
        {
            D3DResource_Release(*resource);
            *resource = nullptr;
        }
    }
    if (clouds->shadowTexture)
        Resource_UnbindAndRelease(&clouds->shadowTexture);
    for (VolumeCloudsCommandBuffer*& buffer : clouds->commandBuffers)
    {
        if (buffer)
        {
            D3DResource_Release(buffer);
            buffer = nullptr;
        }
    }
    clouds->currentCommands = nullptr;

    if (VolumeCloud* cloud = clouds->clouds)
    {
        while (cloud)
        {
            VolumeCloud* const next = cloud->next;
            for (D3DVertexBuffer*& buffer : cloud->vertexBuffers)
            {
                if (buffer)
                {
                    D3DResource_Release(buffer);
                    buffer = nullptr;
                }
            }
            Mem_Free(cloud);
            cloud = next;
        }
        clouds->clouds = nullptr;
    }
    if (VolumeCloudsFlatCloud* cloud = clouds->scriptClouds)
    {
        while (cloud)
        {
            VolumeCloudsFlatCloud* const next = cloud->next;
            Mem_Free(cloud);
            cloud = next;
        }
        clouds->scriptClouds = nullptr;
    }
    if (clouds->cloudTextures)
    {
        FreeTextureList(clouds->cloudTextures, false);
        clouds->cloudTextures = nullptr;
    }
    if (clouds->secondCloudTextures)
    {
        FreeTextureList(clouds->secondCloudTextures, true);
        clouds->secondCloudTextures = nullptr;
    }
    if (VolumeCloudsTextureEntry* entry = clouds->textureAssets)
    {
        while (entry)
        {
            VolumeCloudsTextureEntry* const next = entry->next;
            if (entry->texture)
            {
                Asset_Release(entry->texture);
                entry->texture = nullptr;
            }
            Mem_Free(entry);
            entry = next;
        }
        clouds->textureAssets = nullptr;
    }
    if (clouds->shapeNormalMap)
    {
        Asset_Release(clouds->shapeNormalMap);
        clouds->shapeNormalMap = nullptr;
    }
    D3DDevice_SetTexture(g_device, 0, nullptr, 0x80000000);
    D3DDevice_SetTexture(g_device, 1, nullptr, 0x40000000);
    clouds->isReady = 0;
    clouds->isLocked = 0;
}
