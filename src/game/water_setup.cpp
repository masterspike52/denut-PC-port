#include "game/water_setup.h"

#include <cstring>
#include <initializer_list>

#include "assets/asset_data.h"
#include "core/array.h"
#include "core/asset_id.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/asset_handlers.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/fx_systems.h"
#include "game/model_instance.h"
#include "game/model_textures.h"
#include "game/water_surface.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

namespace
{
template <class T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

constexpr AssetId kNone = 0;                   // dword_82108278
constexpr uint32_t kLockFlags = 0x3000000;     // the vertex buffer locks'
constexpr uint32_t kIndex32 = 6;               // the export buffers' format
constexpr int32_t kSheetCells = 31;            // the sheet's quads a side
constexpr float kSheetStep = 0.032258064f;     // flt_82109E34, 1/31
constexpr uint32_t kSheetBytes = 0xB430;       // 961 quads of four 12-byte points
constexpr uint32_t kSheetExportBytes = 0x3C10; // 3844 floats
constexpr int32_t kSwellLayers = 12;
constexpr uint32_t kSwellLevel = 3;            // the swell volume is read at an eighth of its size
constexpr size_t kEffectWaterpump = 11;        // EffectManager systems' FxWaterpump, at 0x58

// The Xbox locks the texture to get at a slice (0x8263E420); the port has its blocks in the asset.
const uint8_t* SliceData(const TextureAsset* asset, uint32_t slice, uint32_t level = 0)
{
    D3DTexture* texture = nullptr;
    TextureResource_D3DTexture(asset, &texture);
    const uint8_t* const data = D3DTexture_LevelData(texture, slice, level);
    assets::AssetData_Keep(data);
    return data;
}

const TextureAsset* GetTexture(const AssetId* id)
{
    return static_cast<const TextureAsset*>(Asset_Get(id, 0));
}

int32_t Width(const TextureAsset* asset)
{
    return TextureRecord_GetWidth(reinterpret_cast<const TextureRecord*>(asset));
}

int32_t Height(const TextureAsset* asset)
{
    return TextureRecord_GetHeight(reinterpret_cast<const TextureRecord*>(asset));
}

int32_t Frames(const TextureAsset* asset)
{
    return static_cast<uint8_t>(TextureAsset_GetFrameCount(asset));
}

LevelWaterSheet* WaterEntry(LevelWater* water, int32_t index)
{
    return reinterpret_cast<LevelWaterSheet*>(water->sheets->begin + water->sheets->elementSize * index);
}

float* LockExport(D3DIndexBuffer* buffer)
{
    return static_cast<float*>(
        D3DResource_Lock(buffer, 12, 0, Caff_Address(buffer->data), 0, Caff_Address(buffer->data), buffer->size, 2, 0));
}
} // namespace

// 0x82385350
void LevelWater_BuildWhenDelayEnds(LevelWater* water)
{
    if (!water->skipsBodies)
        return;
    if (--water->skipsBodies)
        return;
    water->skipsBodies = -1;
    LevelWater* const current = water->world->water;
    if (void* const background = current->world->background)
        LevelWater_BuildFromBackground(current, static_cast<Entity*>(background));
    water->skipsBodies = 0;
}

// 0x82385678. A grid of another entry first flushes the sheet as a body of its own.
void LevelWater_BuildFromBackground(LevelWater* water, Entity* background)
{
    const auto* const model = reinterpret_cast<const ModelInstance*>(background->model);
    ModelAsset* const asset = model ? model->asset : nullptr;
    const auto* sheet = static_cast<const LevelWaterSheetChunk*>(Model_FindChunk(asset, 24));
    const auto* const grids = static_cast<const LevelWaterGridChunk*>(Model_FindChunk(asset, 38));
    if (grids)
    {
        const auto count = static_cast<int32_t>(Array_Count(water->sheets));
        const auto* const entries = CaffAt<const LevelWaterGrid>(grids->grids);
        for (int32_t i = 0; i < grids->gridCount; ++i)
        {
            if (sheet && sheet->waterEntry != entries[i].waterEntry)
            {
                LevelWater_BuildBody(water, sheet->waterEntry, sheet, nullptr);
                sheet = nullptr;
            }
            if (entries[i].waterEntry < count)
            {
                LevelWater_BuildBody(water, entries[i].waterEntry, sheet, grids);
                sheet = nullptr;
            }
        }
    }
    if (sheet)
        LevelWater_BuildBody(water, sheet->waterEntry, sheet, nullptr);

    if (water->sheets->end != water->sheets->begin)
    {
        const LevelWaterSheet* const first = WaterEntry(water, 0);
        auto* const surface = static_cast<LevelWaterSurfaceSim*>(Mem_Alloc(sizeof(LevelWaterSurfaceSim)));
        water->surfaceSim = surface ? LevelWaterSurfaceSim_Init(surface, water->world, water, &first->corner,
                                                                 1 << water->simSizeShift)
                               : nullptr;
    }
    if (Array* const queued = water->pendingLevels)
    {
        const uint32_t count = Array_Count(queued);
        const auto* record = reinterpret_cast<const uint32_t*>(queued->begin);
        for (uint32_t i = 0; i < count; ++i, record += 7)
            LevelWater_ApplyLevelRecord(water, record);
        Mem_Free(water->pendingLevels);
        water->pendingLevels = nullptr;
    }
}

// 0x82386720. The sheet's corners win over the grid's; the Xbox's free of a body with unk00 set is dead.
void LevelWater_BuildBody(LevelWater* water, int32_t index, const LevelWaterSheetChunk* sheet,
                                     const LevelWaterGridChunk* grids)
{
    if (index >= static_cast<int32_t>(Array_Count(water->sheets)))
        return;
    LevelWaterSheet* const entry = WaterEntry(water, index);
    if (entry->isBuilt)
        return;

    const LevelWaterGrid* grid = nullptr;
    entry->grid = nullptr;
    entry->gridBuffers = nullptr;
    entry->gridIndices = nullptr;
    if (grids)
    {
        const auto* const entries = CaffAt<const LevelWaterGrid>(grids->grids);
        for (int32_t i = 0; i < grids->gridCount; ++i)
        {
            if (entries[i].waterEntry == index)
            {
                grid = &entries[i];
                break;
            }
        }
        if (!grid)
        {
            grids = nullptr;
        }
        else
        {
            entry->grid = grid;
            entry->gridBufferCount = grid->bufferCount;
            entry->gridBuffers = static_cast<D3DVertexBuffer**>(
                Mem_Alloc(static_cast<uint32_t>(sizeof(D3DVertexBuffer*) * entry->gridBufferCount)));
            const auto* const ranges = CaffAt<const LevelWaterGridRange>(grid->ranges);
            for (int32_t i = 0; i < entry->gridBufferCount; ++i)
            {
                auto* const buffer = static_cast<D3DVertexBuffer*>(Mem_Alloc(sizeof(D3DVertexBuffer)));
                entry->gridBuffers[i] = buffer;
                XGSetVertexBufferHeader(ranges[i].indexCount * 36, 0, 0, 0, buffer);
                XGOffsetResourceAddress(buffer, CaffAt<uint8_t>(grid->vertices) + 12 * ranges[i].firstIndex);
            }
        }
    }
    const Vec4* corners = sheet ? sheet->corners : grid ? grid->corners : nullptr;
    if (!corners)
        return;
    entry->corner = corners[0];
    entry->cornerU = corners[1];
    entry->cornerV = corners[2];
    entry->cornerUV = corners[3];

    const bool hasSheet = sheet != nullptr;
    const bool hasGrid = grids != nullptr;
    if (!entry->isBuilt)
    {
        LevelWaterSheet_CreateBuffers(entry, hasSheet, hasGrid);
        LevelWaterSheet_LoadTextures(entry, hasSheet);
        LevelWaterSheet_ReadRippleTexels(entry);
        LevelWaterSheet_ReadSwellTexels(entry);
        LevelWaterSheet_ReadHoleMaskTexels(entry);
        LevelWaterSheet_LoadShaders(entry);
        entry->isBuilt = 1;
    }

    auto* const body = static_cast<LevelWaterBody*>(Mem_Alloc(sizeof(LevelWaterBody)));
    if (!body)
        return;
    body->sheet = entry;
    body->water = water;
    body->world = water->world;
    std::memset(body->unk00, 0, sizeof(body->unk00));
    body->layerEnabled[0] = hasSheet;
    body->layerEnabled[1] = hasGrid;
    body->layers[0].height = 0.0f;
    body->layers[0].flags &= 0x7FFFFFFFu;
    body->layers[1].height = 0.0f;
    body->layers[1].flags &= 0x7FFFFFFFu;
    body->hasCurrent = 0;
    body->currentX = 0.0f;
    body->currentZ = 0.0f;
    body->currentStrength = 20.0f; // flt_821024E4
    body->currentRadius = 500.0f;  // flt_821089D0
    body->currentDuration = 15.0f; // flt_82103878
    body->currentTime = 0.0f;
    body->currentEaseTime = 2.0f;   // flt_820FF0B0
    water->bodies[water->bodyCount++] = body;

    EffectManager* const manager = water->world->effectManager;
    if (!manager)
        return;
    auto* const pump = static_cast<FxWaterpump*>(manager->systems[kEffectWaterpump]);
    if (!pump)
        return;
    auto* const node = static_cast<EffectRenderer::Node*>(Mem_Alloc(sizeof(EffectRenderer::Node)));
    node->instance = reinterpret_cast<EffectInstance*>(body);
    node->next = pump->waterBodies;
    pump->waterBodies = node;
}

// 0x82385818. Quad (row, column) of the sheet is its four points: the corner, along u, along v, and across.
void LevelWaterSheet_CreateBuffers(LevelWaterSheet* entry, bool sheet, bool grid)
{
    if (sheet)
    {
        D3DVertexBuffer* const buffer = D3DDevice_CreateVertexBuffer(kSheetBytes, 0, 0);
        entry->sheetVertices = buffer;
        const uint32_t base = Caff_Address(buffer->data);
        auto* points =
            static_cast<float*>(D3DResource_Lock(buffer, 10, 0, base, 0, base, buffer->size, 0, kLockFlags));
        const Vec4& corner = entry->corner;
        const Vec4 alongU{(entry->cornerU.x - corner.x) * kSheetStep, (entry->cornerU.y - corner.y) * kSheetStep,
                          (entry->cornerU.z - corner.z) * kSheetStep, 0.0f};
        const Vec4 alongV{(entry->cornerV.x - corner.x) * kSheetStep, (entry->cornerV.y - corner.y) * kSheetStep,
                          (entry->cornerV.z - corner.z) * kSheetStep, 0.0f};
        for (int32_t row = 0; row < kSheetCells; ++row)
        {
            const auto r = static_cast<float>(row);
            const Vec4 rowStart{corner.x + alongU.x * r, corner.y + alongU.y * r, corner.z + alongU.z * r, 0.0f};
            for (int32_t column = 0; column < kSheetCells; ++column)
            {
                const auto c = static_cast<float>(column);
                const Vec4 p00{alongV.x * c + rowStart.x, alongV.y * c + rowStart.y, alongV.z * c + rowStart.z, 0.0f};
                const Vec4 p10{p00.x + alongU.x, p00.y + alongU.y, p00.z + alongU.z, 0.0f};
                const Vec4 p01{p00.x + alongV.x, p00.y + alongV.y, p00.z + alongV.z, 0.0f};
                const Vec4 p11{p10.x + alongV.x, p10.y + alongV.y, p10.z + alongV.z, 0.0f};
                for (const Vec4* p : {&p00, &p10, &p01, &p11})
                {
                    points[0] = p->x;
                    points[1] = p->y;
                    points[2] = p->z;
                    points += 3;
                }
            }
        }
        D3DResource_Unlock(entry->sheetVertices, Caff_Address(entry->sheetVertices->data), 0);

        D3DIndexBuffer* const exported = D3DDevice_CreateIndexBuffer(kSheetExportBytes, 0, kIndex32, 0);
        entry->sheetIndices = exported;
        float* const stream = LockExport(exported);
        for (uint32_t i = 0; i < kSheetExportBytes / 4; ++i)
            stream[i] = 1.0f;
        D3DResource_Unlock(entry->sheetIndices, Caff_Address(entry->sheetIndices->data), 0);
        entry->sheetExportStream = stream;
        entry->sheetEnabled = 1;
    }
    if (grid)
    {
        D3DIndexBuffer* const exported =
            D3DDevice_CreateIndexBuffer(static_cast<uint32_t>(entry->grid->vertexCount) << 4, 0, kIndex32, 0);
        entry->gridIndices = exported;
        float* const stream = LockExport(exported);
        for (int32_t i = 0; i < 4 * entry->grid->vertexCount; ++i)
            stream[i] = 1.0f;
        D3DResource_Unlock(entry->gridIndices, Caff_Address(entry->gridIndices->data), 0);
        entry->gridExportStream = stream;
        entry->gridEnabled = 1;
    }
}

// 0x82386000
void LevelWaterSheet_LoadTextures(LevelWaterSheet* entry, bool sheet)
{
    entry->swellVolume = GetTexture(&entry->textureAssets[0]);
    entry->rippleFrames = GetTexture(&entry->textureAssets[6]);
    entry->waveTexture = GetTexture(&entry->textureAssets[4]);
    entry->holeMask = GetTexture(&entry->textureAssets[5]);
    entry->currentFalloff = sheet && !Movie_SameAsset(&entry->textureAssets[7], &kNone) ? GetTexture(&entry->textureAssets[7]) : nullptr;

    for (int32_t i = 0; i < kSwellLayers; ++i)
        entry->swellLayerBlocks[i] = SliceData(entry->swellVolume, static_cast<uint32_t>(i));
    entry->waveBlocks = SliceData(entry->waveTexture, 0);
    entry->holeMaskBlocks = SliceData(entry->holeMask, 0);

    const int32_t frames = Frames(entry->rippleFrames);
    entry->rippleFrameBlocks = static_cast<const uint8_t**>(Mem_Alloc(static_cast<uint32_t>(sizeof(const uint8_t*) * frames)));
    if (frames <= 1)
    {
        entry->rippleFrameBlocks[0] = SliceData(entry->rippleFrames, 0);
    }
    else
    {
        for (int32_t i = 0; i < frames; ++i)
            entry->rippleFrameBlocks[i] = SliceData(entry->rippleFrames, static_cast<uint32_t>(i));
    }

    if (sheet && entry->currentFalloff)
    {
        const int32_t count = Frames(entry->currentFalloff);
        entry->currentFalloffBlocks = static_cast<const uint8_t**>(Mem_Alloc(static_cast<uint32_t>(sizeof(const uint8_t*) * count)));
        for (int32_t i = 0; i < count; ++i)
            entry->currentFalloffBlocks[i] = SliceData(entry->currentFalloff, static_cast<uint32_t>(i));
    }
    else
    {
        entry->currentFalloffBlocks = nullptr;
    }
    entry->holeMaskBlocksAgain = SliceData(entry->holeMask, 0);

    entry->waveTextureSize = Width(entry->waveTexture);
    entry->swellVolumeSize = Width(entry->swellVolume);
    entry->holeMaskSize = Width(entry->holeMask);
    entry->swellNormals = GetTexture(&entry->textureAssets[1]);
    entry->skyColours = GetTexture(&entry->textureAssets[2]);
    entry->foamTexture = GetTexture(&entry->textureAssets[3]);
}

// 0x82385EC8. Each ripple frame's green, a byte a texel.
void LevelWaterSheet_ReadRippleTexels(LevelWaterSheet* entry)
{
    const int32_t width = Width(entry->rippleFrames);
    const int32_t height = Height(entry->rippleFrames);
    const int32_t frames = Frames(entry->rippleFrames);
    entry->rippleWidth = width;
    entry->rippleRowCount = height;
    entry->rippleFrameCount = frames;
    entry->rippleTexels = static_cast<uint8_t*>(Mem_Alloc(static_cast<uint32_t>(frames * height * width)));
    for (int32_t frame = 0; frame < frames; ++frame)
    {
        const uint8_t* const blocks = SliceData(entry->rippleFrames, static_cast<uint32_t>(frame));
        for (int32_t y = 0; y < height; ++y)
        {
            for (int32_t x = 0; x < width; ++x)
                entry->rippleTexels[(frame * height + y) * width + x] =
                    static_cast<uint8_t>(Texture_SampleDxt1Color(blocks, width, x, y) >> 8);
        }
    }
}

// 0x82385DA0. Each of the 12 swell layers' red at mip 3, a byte a texel.
void LevelWaterSheet_ReadSwellTexels(LevelWaterSheet* entry)
{
    const int32_t width = Width(entry->swellVolume) >> 3;
    const int32_t height = Height(entry->swellVolume) >> 3;
    entry->swellStride = width;
    entry->swellRowCount = height;
    entry->swellLayerCount = kSwellLayers;
    entry->swellTexels = static_cast<uint8_t*>(Mem_Alloc(static_cast<uint32_t>(kSwellLayers * height * width)));
    for (int32_t layer = 0; layer < kSwellLayers; ++layer)
    {
        const uint8_t* const blocks = SliceData(entry->swellVolume, static_cast<uint32_t>(layer), kSwellLevel);
        for (int32_t y = 0; y < height; ++y)
        {
            for (int32_t x = 0; x < width; ++x)
                entry->swellTexels[(layer * height + y) * width + x] =
                    static_cast<uint8_t>(Texture_SampleDxt1Color(blocks, width, x, y) >> 16);
        }
    }
}

// 0x82385CA0. The hole mask's blue, a byte a texel.
void LevelWaterSheet_ReadHoleMaskTexels(LevelWaterSheet* entry)
{
    const int32_t width = Width(entry->holeMask);
    const int32_t height = Height(entry->holeMask);
    entry->holeMaskStride = width;
    entry->holeMaskRowCount = height;
    entry->holeMaskLayerCount = 1;
    entry->holeMaskTexels = static_cast<uint8_t*>(Mem_Alloc(static_cast<uint32_t>(height * width)));
    const uint8_t* const blocks = SliceData(entry->holeMask, 0);
    for (int32_t y = 0; y < height; ++y)
    {
        for (int32_t x = 0; x < width; ++x)
            entry->holeMaskTexels[y * width + x] = static_cast<uint8_t>(Texture_SampleDxt1Color(blocks, width, x, y));
    }
}

// 0x82385B70
void LevelWaterSheet_LoadShaders(LevelWaterSheet* entry)
{
    entry->usesOwnPixelShader = !Movie_SameAsset(&entry->pixelShaderAsset, &kNone);
    entry->usesOwnVertexShader = !Movie_SameAsset(&entry->vertexShaderAsset, &kNone);
    if (entry->usesOwnVertexShader)
    {
        void* const code = Asset_Get(&entry->vertexShaderAsset, 0);
        entry->vertexShader = D3DDevice_CreateVertexShader(code);
        Asset_Release(code);
        entry->activeTurnCount = entry->turnCount;
    }
    if (!entry->usesOwnPixelShader)
        return;
    void* const code = Asset_Get(&entry->pixelShaderAsset, 0);
    entry->pixelShader = D3DDevice_CreatePixelShader(code);
    Asset_Release(code);
    entry->extraTextureCount = entry->extraTextureAssetCount;
    entry->extraTextures = entry->extraTextureCount
                       ? static_cast<const TextureAsset**>(
                             Mem_Alloc(static_cast<uint32_t>(sizeof(const TextureAsset*) * entry->extraTextureCount)))
                       : nullptr;
    for (int32_t i = 0; i < entry->extraTextureCount; ++i)
        entry->extraTextures[i] = GetTexture(&entry->extraTextureAssets[i]);
}

namespace
{
void ReleaseAsset(const void* asset)
{
    Asset_Release(const_cast<void*>(asset));
}

// Locks and unlocks an export buffer, then releases it.
void ReleaseExport(D3DIndexBuffer* buffer)
{
    LockExport(buffer);
    D3DResource_Unlock(buffer, Caff_Address(buffer->data), 0);
    D3DResource_Release(buffer);
}
} // namespace

// 0x82386450
void LevelWater_ReleaseSheets(LevelWater* water)
{
    const int32_t count = static_cast<int32_t>(Array_Count(water->sheets));
    for (int32_t i = 0; i < count; ++i)
    {
        LevelWaterSheet* const entry = WaterEntry(water, i);
        if (!entry->isBuilt)
            continue;
        entry->isBuilt = 0;
        if (entry->sheetEnabled)
        {
            LockExport(entry->sheetIndices);
            D3DResource_Unlock(entry->sheetIndices, Caff_Address(entry->sheetIndices->data), 0);
            D3DResource_Release(entry->sheetVertices);
            D3DResource_Release(entry->sheetIndices);
            entry->sheetVertices = nullptr;
            entry->sheetIndices = nullptr;
            entry->sheetExportStream = nullptr;
            entry->sheetEnabled = 0;
        }
        if (entry->gridEnabled)
        {
            for (int32_t k = 0; k < entry->gridBufferCount; ++k)
            {
                // The Xbox first waits until the GPU is done with the header; the port's GPU never reads it.
                if (entry->gridBuffers[k])
                    Mem_Free(entry->gridBuffers[k]);
                entry->gridBuffers[k] = nullptr;
            }
            if (entry->gridBuffers)
                Mem_Free(entry->gridBuffers);
            entry->gridBuffers = nullptr;
            ReleaseExport(entry->gridIndices);
            entry->gridIndices = nullptr;
            entry->gridExportStream = nullptr;
            entry->gridEnabled = 0;
        }
        if (entry->usesOwnVertexShader && entry->vertexShader)
            Resource_UnbindVertexShaderAndRelease(&entry->vertexShader);
        if (entry->usesOwnPixelShader)
        {
            for (int32_t k = 0; k < entry->extraTextureCount; ++k)
                ReleaseAsset(entry->extraTextures[k]);
            if (entry->extraTextures)
                Mem_Free(entry->extraTextures);
            entry->extraTextures = nullptr;
            if (entry->pixelShader)
                Resource_UnbindPixelShaderAndRelease(&entry->pixelShader);
        }
        if (entry->rippleFrameBlocks)
            Mem_Free(entry->rippleFrameBlocks);
        entry->rippleFrameBlocks = nullptr;
        ReleaseAsset(entry->swellNormals);
        ReleaseAsset(entry->skyColours);
        ReleaseAsset(entry->foamTexture);
        if (entry->currentFalloffBlocks)
            Mem_Free(entry->currentFalloffBlocks);
        entry->currentFalloffBlocks = nullptr;
        if (entry->rippleTexels)
            Mem_Free(entry->rippleTexels);
        entry->rippleTexels = nullptr;
        if (entry->swellTexels)
            Mem_Free(entry->swellTexels);
        entry->swellTexels = nullptr;
        if (entry->holeMaskTexels)
            Mem_Free(entry->holeMaskTexels);
        entry->holeMaskTexels = nullptr;
        ReleaseAsset(entry->swellVolume);
        ReleaseAsset(entry->waveTexture);
        ReleaseAsset(entry->holeMask);
        ReleaseAsset(entry->rippleFrames);
        if (entry->currentFalloff)
            ReleaseAsset(entry->currentFalloff);
    }
}

// 0x82385568
void LevelWater_DestroyBodiesAndSim(LevelWater* water)
{
    for (LevelWaterBody*& body : water->bodies)
    {
        if (body)
        {
            Mem_Free(body);
            body = nullptr;
        }
    }
    LevelWater_ReleaseSheets(water);
    LevelWaterSurfaceSim* const surface = water->surfaceSim;
    if (!surface)
        return;
    Resource_UnbindAndRelease(&surface->stateTexture);
    Resource_UnbindAndRelease(&surface->normalMap);
    Resource_UnbindAndRelease(&surface->scratchTexture);
    if (surface->renderTarget)
    {
        D3DResource_Release(surface->renderTarget);
        surface->renderTarget = nullptr;
    }
    if (surface->unk6C)
    {
        D3DResource_Release(surface->unk6C);
        surface->unk6C = nullptr;
    }
    if (surface->densityTexture)
        Resource_UnbindAndRelease(&surface->densityTexture);
    if (surface->densityBuffer) // the Xbox first waits for the fence of its last use, which is the renderer's to do
    {
        D3DResource_Release(surface->densityBuffer);
        surface->densityBuffer = nullptr;
        surface->averageDensity = nullptr;
    }
    Mem_Free(surface);
    water->surfaceSim = nullptr;
}
