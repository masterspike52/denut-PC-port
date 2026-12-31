#include "game/model_textures.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/asset_id.h"
#include "core/block_pool.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/io/io_command.h"
#include "core/math.h"
#include "core/memory.h"
#include "core/recursive_lock.h"
#include "core/string_util.h"
#include "core/texture_pools.h"
#include "game/asset_handlers.h"
#include "game/avatar_queries.h"
#include "game/camera.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/render_graph.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "platform/platform.h"

namespace
{
template <typename T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

// The graph a render graph chunk's first word points at.
const RenderGraph* GraphOf(const void* chunk)
{
    return CaffAt<const RenderGraph>(*static_cast<const uint32_t*>(chunk));
}

// The graph's per-texture address slots.
uint32_t* TextureSlots(const RenderGraph* graph)
{
    return CaffAt<uint32_t>(graph->textures);
}

// The name the graph's "texturefile<index>" property gives, or null.
const char* TextureFileName(const RenderGraph* graph, uint32_t index)
{
    uint32_t name = 0;
    char key[32];
    String_Printf(key, sizeof(key), "texturefile%d", index);
    const RenderGraphProperty* property;
    if (RenderGraph_FindProperty(graph, key, 0, &property))
        RenderGraphProperty_GetValueIfGiven(property, &name);
    return name ? CaffAt<const char>(name) : nullptr;
}

// The PC's stand-in for Asset_Request writing a 32-bit slot: slots hold the asset's address.
void StoreTextureAddress(IoResult* result, void* slot)
{
    if (!result->status)
        *static_cast<uint32_t*>(slot) = Caff_Address(result->buffer.load(std::memory_order_acquire));
}

const RenderGraph* GraphOfModel(ModelAsset* model)
{
    const auto* chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->parts));
    return GraphOf(chunks->chunks[kModelRenderGraphSlot]);
}

ModelTextureBinding* EntriesOfModel(ModelAsset* model)
{
    return static_cast<ModelTextureBinding*>(reinterpret_cast<ModelChunks*>(Caff_Pointer(model->parts))->renderGraph);
}
} // namespace

// 0x822D7AE0. Drops each streamed texture's mip asset, marking the copies stale once it's gone.
void ModelAsset_DropMips(ModelAsset* model)
{
    const RenderGraph* const graph = GraphOfModel(model);
    ModelTextureBinding* const entries = EntriesOfModel(model);
    for (uint32_t i = 0; i < static_cast<uint32_t>(graph->textureCount); ++i)
    {
        StreamedTexture* const texture = entries[i].streamedTexture;
        if (!texture)
            continue;
        ScopedRecursiveLock paint(&g_texturePaintLock);
        ScopedRecursiveLock lock(&g_streamedTextureLock);
        if (texture->mipAsset && !Asset_Release(texture->mipAsset))
        {
            texture->mipAsset = nullptr;
            texture->flags |= kStreamedTextureMipsStale;
        }
    }
}

// 0x822D7BA0. Gets each streamed texture's mip asset again and refreshes the copies from it and the top.
void ModelAsset_RestoreMips(ModelAsset* model)
{
    const RenderGraph* const graph = GraphOfModel(model);
    ModelTextureBinding* const entries = EntriesOfModel(model);
    for (uint32_t i = 0; i < static_cast<uint32_t>(graph->textureCount); ++i)
    {
        StreamedTexture* const texture = entries[i].streamedTexture;
        if (!texture)
            continue;
        texture->mipAsset = static_cast<TextureAsset*>(Asset_Get(&texture->mipId, 0));
        ScopedRecursiveLock paint(&g_texturePaintLock);
        ScopedRecursiveLock lock(&g_streamedTextureLock);
        std::memcpy(texture->mipRecord, texture->mipAsset, TextureResource_RecordSize(texture->mipAsset));
        if (texture->topAsset && !(texture->flags & kStreamedTextureTopLoading) &&
            !(texture->flags & kStreamedTextureTopQueued))
        {
            const auto* const top = static_cast<const TextureAsset*>(texture->topAsset);
            std::memcpy(texture->topRecord, top, TextureResource_RecordSize(top));
            TextureResource_TakeMipLevels(texture->topRecord, texture->mipRecord);
        }
        texture->flags &= ~kStreamedTextureMipsStale;
    }
}

// 0x822D7ED0. Initialises the graph, then its textures: those in the asset get their headers, the rest are bound by
// their "texturefile" name, or get "missingTexture" without one. "EnvMapShared" is left for
// ModelRenderGraph_FinishTextures.
void ModelRenderGraph_Bind(void* chunk, void** out, LoadAssetRequest* request)
{
    const RenderGraph* graph = GraphOf(chunk);
    RenderGraph_Init(nullptr, graph);
    if (!graph->textureCount)
    {
        *out = nullptr;
        return;
    }
    auto* entries = static_cast<ModelTextureBinding*>(Mem_AllocZeroed(sizeof(ModelTextureBinding) * graph->textureCount));
    *out = entries;
    for (uint32_t i = 0; i < static_cast<uint32_t>(graph->textureCount); ++i)
    {
        uint32_t* const slot = &TextureSlots(graph)[i];
        if (*slot)
        {
            TextureResource_Init(nullptr, CaffAt<const TextureAsset>(*slot));
            continue;
        }
        if (const char* name = TextureFileName(graph, i))
        {
            if (String_CompareNoCase(name, "EnvMapShared"))
                ModelTexture_BindByName(name, slot, &entries[i], request);
            continue;
        }
        AssetId missing;
        NamedAssets_Find("missingTexture", &missing);
        if (request)
            Asset_Request(&missing, nullptr, 3, request, 1, StoreTextureAddress, slot);
        else
            *slot = Caff_Address(Asset_Get(&missing, 0));
        entries[i].isMissing = 1;
    }
}

// 0x822D8078. Fills the slots still empty once loaded: streamed textures with their record, "EnvMapShared" with
// g_sharedEnvMap.
void ModelRenderGraph_FinishTextures(void* chunk, ModelTextureBinding* entries)
{
    const RenderGraph* graph = GraphOf(chunk);
    for (uint32_t i = 0; i < static_cast<uint32_t>(graph->textureCount); ++i)
    {
        uint32_t* const slot = &TextureSlots(graph)[i];
        if (*slot)
            continue;
        if (entries[i].streamedTexture)
        {
            StreamedTexture_Bind(&entries[i], slot);
            continue;
        }
        const char* name = TextureFileName(graph, i);
        if (name && !String_CompareNoCase(name, "EnvMapShared"))
        {
            if (g_sharedEnvMapUsers++ == 0)
                dword_82E19974 = -1;
            *slot = Caff_Address(g_sharedEnvMap);
        }
    }
}

// 0x822D8198. Lets go of each texture the graph bound: a streamed one is freed with its last user, unless its top
// is loading. Then the graph's resources are released.
void ModelAsset_ReleaseTextures(void* chunk, ModelTextureBinding* entries)
{
    const RenderGraph* graph = GraphOf(chunk);
    for (uint32_t i = 0; i < static_cast<uint32_t>(graph->textureCount); ++i)
    {
        uint32_t* const slot = &TextureSlots(graph)[i];
        const char* name = TextureFileName(graph, i);
        if (!name)
        {
            // The Xbox passes a texture the asset holds to DoNothing.
            if (entries[i].isMissing)
                Asset_Release(CaffAt<void>(*slot));
        }
        else if (!String_CompareNoCase(name, "EnvMapShared"))
        {
            --g_sharedEnvMapUsers;
        }
        else
        {
            ScopedRecursiveLock lock(&g_streamedTextureLock);
            char base[128];
            int32_t isMip;
            int32_t isTop;
            TextureName_Split(name, base, &isMip, &isTop);
            if (isMip || isTop)
            {
                StreamedTexture* texture = StreamedTextures_Find(AssetId_FromName(base, 0));
                if (--texture->userCount)
                {
                    if (texture->mipAsset && !Asset_Release(texture->mipAsset))
                    {
                        texture->mipAsset = nullptr;
                        texture->flags |= kStreamedTextureMipsStale;
                    }
                }
                else if (!(texture->flags & kStreamedTextureTopLoading))
                {
                    StreamedTexture_Free(texture);
                }
            }
            else if (*slot)
            {
                Asset_Release(CaffAt<void>(*slot));
            }
            *slot = 0;
        }
        *slot = 0;
    }
    ModelAsset_ReleaseResources(graph);
}

// 0x822D8FA0. A name ending in "mip" or "top" binds the streamed texture of the rest, made on first use; any
// other is loaded as it is.
void ModelTexture_BindByName(const char* name, uint32_t* slot, ModelTextureBinding* entry, LoadAssetRequest* request)
{
    ScopedRecursiveLock lock(&g_streamedTextureLock);
    char base[128];
    int32_t isMip;
    int32_t isTop;
    TextureName_Split(name, base, &isMip, &isTop);
    const AssetId id = AssetId_FromName(base, 0);
    if (isTop || isMip)
    {
        if (StreamedTexture* texture = StreamedTextures_Find(id))
        {
            ++texture->userCount;
            StreamedTexture_RequestMips(base, request, texture);
            entry->streamedTexture = texture;
        }
        else
        {
            StreamedTexture_Create(id, base, entry);
            StreamedTexture_RequestMips(base, request, entry->streamedTexture);
        }
        entry->isTop = isTop;
        return;
    }
    AssetId full = AssetId_FromName(name, 0);
    if (request)
    {
        ++g_textureLoadsInFlight;
        Asset_Request(&full, nullptr, 3, request, 1, Texture_OnRequestDone, slot);
    }
    else
    {
        *slot = Caff_Address(Asset_Get(&full, 0));
    }
}

// 0x822D90F0. Gives the slot the texture's record: for a mip texture a copy of the mip record, refreshed while
// stale; for a top texture the copy that takes the top's levels, made once with no levels.
void StreamedTexture_Bind(ModelTextureBinding* entry, uint32_t* slot)
{
    ScopedRecursiveLock lock(&g_streamedTextureLock);
    if (!entry)
        return;
    StreamedTexture* texture = entry->streamedTexture;
    if (!texture)
        return;
    if (!entry->isTop)
    {
        if (!texture->mipRecord || (texture->flags & kStreamedTextureMipsStale))
        {
            const uint32_t size = TextureResource_RecordSize(texture->mipAsset);
            if (!texture->mipRecord)
                texture->mipRecord = static_cast<TextureAsset*>(Mem_Alloc(size));
            std::memcpy(texture->mipRecord, texture->mipAsset, size);
            texture->flags &= ~kStreamedTextureMipsStale;
        }
        *slot = Caff_Address(texture->mipRecord);
        return;
    }
    if (!texture->topRecord && !(texture->flags & kStreamedTextureNoTop))
    {
        const uint32_t size = TextureResource_RecordSize(texture->mipAsset);
        texture->topRecord = static_cast<TextureAsset*>(Mem_Alloc(size));
        std::memcpy(texture->topRecord, texture->mipAsset, size);
        texture->topRecord->levelCount = 0;
    }
    *slot = Caff_Address(texture->topRecord);
}

// 0x822D96B0. Wants or stops wanting the top levels of each of the model's streamed textures: wanting one loads
// its top, and dropping one queues its top for release unless bit 6 or 7 holds it.
void ModelAsset_SetTopMipsWanted(ModelAsset* model, int32_t load)
{
    ScopedRecursiveLock lock(&g_streamedTextureLock);
    const RenderGraph* graph = GraphOfModel(model);
    ModelTextureBinding* entries = EntriesOfModel(model);
    const uint8_t wantedBit = static_cast<uint8_t>((load & 1) << 4);
    for (int32_t i = 0; i < graph->textureCount; ++i)
    {
        StreamedTexture* texture = entries[i].streamedTexture;
        if (!texture)
            continue;
        const uint8_t flags = texture->flags;
        const bool wanted = (flags & kStreamedTextureWanted) != 0;
        if (!wanted && load)
        {
            texture->flags = static_cast<uint8_t>((flags & ~kStreamedTextureWanted) | wantedBit);
            StreamedTexture_RequestLoad(texture);
        }
        else if (wanted && !load && !(flags & 0x40) && !(flags & 0x80))
        {
            texture->flags = static_cast<uint8_t>(flags & ~kStreamedTextureWanted);
            StreamedTexture_QueueTopRelease(texture);
        }
        texture->flags = static_cast<uint8_t>((texture->flags & ~kStreamedTextureWanted) | wantedBit);
    }
}

// 0x822D9838. Waits out the texture loads in flight, then takes and drops the texture lock once.
void World_PrepareForLoad()
{
    while (g_textureLoadsInFlight.load())
        LoadingScreen_KeepAlive();
    std::atomic_thread_fence(std::memory_order_acquire);
    RecursiveLock_Enter(&g_streamedTextureLock, 0, platform::CurrentThreadId() + 1);
    LoadingScreen_KeepAlive();
    RecursiveLock_Leave(&g_streamedTextureLock);
}

// 0x822D98A8. Copies the name into base (128 bytes) and strips a "mip" or "top" ending, saying which it was.
void TextureName_Split(const char* name, char* base, int32_t* isMip, int32_t* isTop)
{
    std::strncpy(base, name, 128);
    base[127] = '\0';
    const size_t length = std::strlen(base);
    // The Xbox compares the three bytes before the end even when the name is shorter.
    if (length < 3)
    {
        *isMip = 0;
        *isTop = 0;
        return;
    }
    char* const suffix = base + length - 3;
    *isMip = std::strcmp(suffix, "mip") == 0;
    *isTop = std::strcmp(suffix, "top") == 0;
    if (*isMip || *isTop)
        *suffix = '\0';
}

// 0x822D99D8
void StreamedTexture_OnRequestDone(IoResult* result, void* userData)
{
    StreamedTexture_OnLoaded(static_cast<StreamedTextureLoad*>(userData), result->status);
}

// 0x822D99E8. A top's load gives the top copy the top's levels, or frees the texture when nothing uses it any
// more. A mip's load marks a texture whose smaller side is at most 16 as needing no top.
void StreamedTexture_OnLoaded(StreamedTextureLoad* load, uint32_t status)
{
    ScopedRecursiveLock lock(&g_streamedTextureLock);
    StreamedTexture* texture = load->texture;
    if (load->isTop)
    {
        texture->flags &= ~kStreamedTextureTopLoading;
        if (load->poolBlock)
            TexturePools_Free(load->poolBlock);
        texture = load->texture;
        if (!texture->userCount)
        {
            // The Xbox leaves g_textureLoadsInFlight counting this load, and the next world's wait for it never ends.
            StreamedTexture_Free(texture);
            Mem_Free(load);
            --g_textureLoadsInFlight;
            return;
        }
        if (texture->topAsset && !status)
        {
            auto* top = static_cast<const TextureAsset*>(texture->topAsset);
            std::memcpy(texture->topRecord, top, TextureResource_RecordSize(top));
            TextureResource_TakeMipLevels(texture->topRecord, texture->mipRecord);
        }
        else
        {
            texture->topAsset = nullptr;
        }
    }
    else if (texture->mipAsset && !status)
    {
        const float height = static_cast<float>(TextureRecord_GetHeight(reinterpret_cast<const TextureRecord*>(texture->mipAsset)));
        const float width =
            static_cast<float>(TextureRecord_GetWidth(reinterpret_cast<const TextureRecord*>(load->texture->mipAsset)));
        const float smaller = width - height >= 0.0f ? height : width;
        if (smaller <= 16.0f)
            load->texture->flags |= kStreamedTextureNoTop;
    }
    load->poolBlock = nullptr;
    Mem_Free(load);
    --g_textureLoadsInFlight;
}

// 0x822D9B68. The PC stores the texture's address here, where the Xbox had Asset_Request write it.
void Texture_OnRequestDone(IoResult* result, void* userData)
{
    StoreTextureAddress(result, userData);
    --g_textureLoadsInFlight;
}

uint8_t g_gridCellToggles[2]; // 0x82E294C4

// The streamed texture in g_streamedTexturePool's block at index.
static StreamedTexture* TextureAtBlock(uint16_t index)
{
    return reinterpret_cast<StreamedTexture*>(g_streamedTexturePool->data + g_streamedTexturePool->blockSize * index);
}

// Inlined on the Xbox: the next texture of a world grid cell's list, two to a node, or null at its end.
static StreamedTexture* NextCellTexture(WorldGridNode*& node, bool& second)
{
    if (!node)
        return nullptr;
    StreamedTexture* const texture = TextureAtBlock(node->blocks[second ? 1 : 0]);
    if (second)
    {
        node = node->next;
        second = false;
    }
    else if (node->blocks[1] == 0xFFFF)
    {
        node = nullptr;
    }
    else
    {
        second = true;
    }
    return texture;
}

// 0x822D9B98. Releases the cell a viewport left last time, or else moves the first viewport whose camera is
// in a new cell there and loads that cell's textures; false when there was neither.
bool WorldTextureStreaming_UpdateCells(WorldTextureStreaming* block)
{
    if (!block->grid.cells)
        return false;
    if (g_leftGridCell)
    {
        WorldGridNode* node = *g_leftGridCell;
        bool second = false;
        while (StreamedTexture* const texture = NextCellTexture(node, second))
        {
            bool held = false;
            for (int32_t viewport = 0; viewport < 2 && !held; ++viewport)
                held = g_viewportCameras[viewport] && texture->lastWanted[viewport] == g_gridCellToggles[viewport];
            if (held)
                continue;
            const uint8_t flags = texture->flags;
            texture->flags = static_cast<uint8_t>(flags & ~kStreamedTextureInCell);
            if (!(flags & kStreamedTextureNear))
                StreamedTexture_QueueTopRelease(texture);
        }
        g_leftGridCell = nullptr;
        return true;
    }
    for (int32_t viewport = 0; viewport < 2; ++viewport)
    {
        if (!g_viewportCameras[viewport])
            continue;
        WorldGridNode** const cell = World_GridGetCellAtPos(&block->grid, &g_viewportEyes[viewport]);
        if (cell == g_viewportGridCells[viewport] || !cell)
            continue;
        g_gridCellToggles[viewport] = !g_gridCellToggles[viewport];
        g_leftGridCell = g_viewportGridCells[viewport];
        g_viewportGridCells[viewport] = cell;
        WorldGridNode* node = *cell;
        bool second = false;
        while (StreamedTexture* const texture = NextCellTexture(node, second))
        {
            texture->lastWanted[viewport] = g_gridCellToggles[viewport];
            texture->flags |= kStreamedTextureInCell;
            StreamedTexture_RequestLoad(texture);
        }
        return true;
    }
    return false;
}

// 0x822D86F0. Takes the textures of the left cell and both viewports' cells out of their cells, letting the ones no
// camera is near go; then frees the cells and the node blocks.
void WorldGrid_Free(WorldGrid* grid)
{
    ScopedRecursiveLock gridLock(&grid->lock);
    ScopedRecursiveLock lock(&g_streamedTextureLock);
    if (!grid->cells)
        return;
    const auto leave = [](WorldGridNode** cell) {
        if (!cell)
            return;
        WorldGridNode* node = *cell;
        bool second = false;
        while (StreamedTexture* const texture = NextCellTexture(node, second))
        {
            const uint8_t flags = texture->flags;
            texture->flags = static_cast<uint8_t>(flags & ~kStreamedTextureInCell);
            if (!(flags & kStreamedTextureNear))
                StreamedTexture_QueueTopRelease(texture);
        }
    };
    leave(g_leftGridCell);
    for (WorldGridNode** cell : g_viewportGridCells)
        leave(cell);
    g_viewportGridCells[0] = nullptr;
    g_viewportGridCells[1] = nullptr;
    g_leftGridCell = nullptr;
    for (int32_t i = grid->cellCounts[0] * grid->cellCounts[1] * grid->cellCounts[2]; i; --i)
        LoadingScreen_KeepAlive();
    Mem_Free(grid->cells);
    grid->cells = nullptr;
    for (void* block : grid->nodeBlocks)
    {
        if (block)
            Mem_Free(block);
    }
    grid->nodeBlocks.clear();
    grid->usedNodes = 0;
}

// 0x822D8458
void WorldGrid_Init(WorldGrid* grid, const Vec4* min, const Vec4* max)
{
    constexpr float kMostCells = 20.0f;
    ScopedRecursiveLock lock(&grid->lock);
    const float low[3] = {min->x, min->y, min->z};
    const float high[3] = {max->x, max->y, max->z};
    const int32_t sizes[3] = {grid->wantedCellSizeX, grid->wantedCellSizeY, grid->wantedCellSizeZ};
    for (int32_t axis = 0; axis < 3; ++axis)
    {
        uint32_t cells = 1;
        if (!g_isOnline)
        {
            // The Xbox rounds to nearest with fctid, after adding just under a half.
            const float wanted = (high[axis] - low[axis]) / static_cast<float>(static_cast<uint32_t>(sizes[axis]));
            cells = static_cast<uint32_t>(std::llrint(wanted + 0.49999999));
        }
        grid->cellCounts[axis] = static_cast<int32_t>(std::min(static_cast<float>(cells), kMostCells));
    }
    if (!grid->cellCounts[0] || !grid->cellCounts[1] || !grid->cellCounts[2])
        return;
    for (int32_t axis = 0; axis < 3; ++axis)
    {
        grid->lowCorner[axis] = low[axis];
        grid->highCorner[axis] = high[axis];
        grid->cellSize[axis] = (high[axis] - low[axis]) / static_cast<float>(grid->cellCounts[axis]);
    }
    const uint32_t count = static_cast<uint32_t>(grid->cellCounts[0] * grid->cellCounts[1] * grid->cellCounts[2]);
    grid->cells = static_cast<WorldGridNode**>(Mem_Alloc(sizeof(WorldGridNode*) * count));
    std::fill_n(grid->cells, count, nullptr);
}

// 0x822D8A50
void WorldGrid_AddTexture(WorldGrid* grid, const StreamedTexture* texture, const Vec4& centre, float radius)
{
    constexpr int32_t kBlockNodes = 4096;
    constexpr uint16_t kNone = 0xFFFF;
    ScopedRecursiveLock lock(&grid->lock);
    if (Float_IsNearZero(radius))
        return;
    const float middle[3] = {centre.x, centre.y, centre.z};
    int32_t first[3];
    int32_t last[3];
    for (int32_t axis = 0; axis < 3; ++axis)
    {
        const float scale = 1.0f / grid->cellSize[axis];
        const auto cellAt = [&](float at) {
            const auto cell = static_cast<int32_t>((at - grid->lowCorner[axis]) * scale);
            return std::min(std::max(cell, 0), grid->cellCounts[axis] - 1);
        };
        first[axis] = cellAt(middle[axis] - radius);
        last[axis] = cellAt(middle[axis] + radius);
    }

    const BlockPool* const pool = g_streamedTexturePool;
    const auto index =
        static_cast<uint16_t>((reinterpret_cast<const uint8_t*>(texture) - pool->data) / pool->blockSize);
    const auto listIn = [&](WorldGridNode** cell) {
        WorldGridNode* const spare = static_cast<WorldGridNode*>(grid->nodeBlocks.back()) + grid->usedNodes;
        WorldGridNode* node = *cell;
        if (!node)
        {
            *spare = WorldGridNode{nullptr, {index, kNone}};
            *cell = spare;
            ++grid->usedNodes;
            return;
        }
        while (node->next && node->blocks[1] != kNone)
        {
            if (node->blocks[0] == index || node->blocks[1] == index)
                return;
            node = node->next;
        }
        if (node->blocks[1] == kNone)
        {
            node->blocks[1] = index;
            return;
        }
        *spare = WorldGridNode{nullptr, {index, kNone}};
        node->next = spare;
        ++grid->usedNodes;
    };
    for (int32_t x = first[0]; x <= last[0]; ++x)
    {
        for (int32_t y = first[1]; y <= last[1]; ++y)
        {
            for (int32_t z = first[2]; z <= last[2]; ++z)
            {
                if (grid->nodeBlocks.empty() || grid->usedNodes >= kBlockNodes)
                {
                    grid->usedNodes = 0;
                    auto* const nodes = static_cast<WorldGridNode*>(Mem_Alloc(sizeof(WorldGridNode) * kBlockNodes));
                    if (nodes)
                        std::fill_n(nodes, kBlockNodes, WorldGridNode{nullptr, {kNone, kNone}});
                    grid->nodeBlocks.push_back(nodes);
                }
                listIn(&grid->cells[(grid->cellCounts[1] * z + y) * grid->cellCounts[0] + x]);
            }
        }
    }
}

// 0x822D91F8. Makes the grid over the world's scenery and lists the textures of its model and attachments there.
uint32_t WorldTextureStreaming_BuildGrid(void* param)
{
    auto* const world = static_cast<GameWorld*>(param);
    WorldTextureStreaming* const block = &world->textureGrid;
    ScopedRecursiveLock paint(&g_texturePaintLock);
    ScopedRecursiveLock gridLock(&block->grid.lock);
    const auto* const scenery = static_cast<const Entity*>(world->background);
    if (!scenery)
        return 0;
    auto* const model = reinterpret_cast<ModelInstance*>(scenery->model);
    ++g_textureLoadsInFlight;
    ++g_texturePaintThreads;
    const RenderGraph* const graph = GraphOfModel(model->asset);
    const ModelTextureBinding* const entries = EntriesOfModel(model->asset);
    Vec4 min{};
    Vec4 max{};
    Entity_GetScaledLocalBox(scenery, &min, &max);
    WorldGrid_Init(&block->grid, &min, &max);
    if (!block->grid.cells)
    {
        --g_textureLoadsInFlight; // the Xbox leaves g_texturePaintThreads counting this thread
        return 0;
    }
    WorldTextureStreaming_AddAttachments(model, block);
    for (int32_t i = 0; i < graph->textureCount; ++i)
    {
        const StreamedTexture* const texture = entries[i].streamedTexture;
        if (!entries[i].isTop || !texture)
            continue;
        const Matrix44 frame = scenery->transform;
        Vec4 centre{};
        float radius = 0.0f;
        RenderGraph_GetTextureLoadSphere(model->renderGraph->graph, i, static_cast<float>(texture->mipAsset->levelCount), &frame, &centre,
                               &radius);
        WorldGrid_AddTexture(&block->grid, texture, centre, radius);
    }
    --g_textureLoadsInFlight;
    --g_texturePaintThreads;
    return 0;
}

// 0x822D9400
void Entity_RegisterStreamedTextures(Entity* entity)
{
    constexpr float kFlat = 1e-5f;
    constexpr uint32_t kProcessor = 2;
    auto* const model = reinterpret_cast<ModelInstance*>(entity->model);
    if (!model)
        return;
    const RenderGraph* const graph = GraphOfModel(model->asset);
    const ModelTextureBinding* const entries = EntriesOfModel(model->asset);
    GameWorld* const world = entity->world;
    if (world->background == entity)
    {
        Vec4 min{};
        Vec4 max{};
        Entity_GetScaledLocalBox(entity, &min, &max);
        const auto apart = [](float low, float high) { return low < high - kFlat || low > high + kFlat; };
        if (apart(min.x, max.x) && apart(min.y, max.y) && apart(min.z, max.z))
        {
            // The thread reads the mips of every texture, so those still loading are waited for first, unlike on the
            // Xbox. The Xbox gives it a 0x4000-byte stack.
            World_PrepareForLoad();
            if (void* const thread = platform::CreateGameThread(WorldTextureStreaming_BuildGrid, world, nullptr))
            {
                platform::SetThreadPriority(thread, platform::kGamePriority);
                platform::SetThreadProcessor(thread, kProcessor);
                platform::ResumeGameThread(thread);
                platform::CloseGameThread(thread);
            }
            return;
        }
    }
    ScopedRecursiveLock lock(&g_streamedTextureLock);
    ModelAttachments_AddTextureUsers(model);
    for (int32_t i = 0; i < graph->textureCount; ++i)
    {
        StreamedTexture* const texture = entries[i].streamedTexture;
        if (!entries[i].isTop || !texture)
            continue;
        auto* const user = static_cast<StreamedTextureUser*>(InlineArray_Push(&texture->entityUsers));
        user->entity = entity;
        user->textureIndex = static_cast<uint16_t>(i);
    }
}

// 0x822D9590
void Entity_UnregisterStreamedTextures(Entity* entity, WorldTextureStreaming* block)
{
    while (g_texturePaintThreads.load())
        LoadingScreen_KeepAlive();
    ScopedRecursiveLock paint(&g_texturePaintLock);
    ScopedRecursiveLock gridLock(&block->grid.lock);
    ScopedRecursiveLock lock(&g_streamedTextureLock);
    auto* const model = reinterpret_cast<ModelInstance*>(entity->model);
    if (!model)
        return;
    const RenderGraph* const graph = GraphOfModel(model->asset);
    const ModelTextureBinding* const entries = EntriesOfModel(model->asset);
    ModelAttachments_RemoveTextureUsers(model);
    for (int32_t i = 0; i < graph->textureCount; ++i)
    {
        StreamedTexture* const texture = entries[i].streamedTexture;
        if (!entries[i].isTop || !texture)
            continue;
        for (auto* user = InlineArray_Begin<StreamedTextureUser>(texture->entityUsers);
             user < InlineArray_End<StreamedTextureUser>(texture->entityUsers); ++user)
        {
            if (user->entity == entity)
            {
                InlineArray_RemoveUnordered(&texture->entityUsers, user);
                break;
            }
        }
    }
}

// 0x822D9E38. Steps the cursor through the streamed textures, about 150 users' worth a call: a texture a
// camera is near enough to gets its top levels, and one it has left behind lets them go.
void StreamedTextures_UpdateByDistance()
{
    if (g_streamedTextures.empty())
        return;
    uint32_t users = 0;
    if (!g_hasTextureCursor)
    {
        g_streamedTextureCursor = g_streamedTextures.begin();
        g_hasTextureCursor = 1;
    }
    const auto start = g_streamedTextureCursor;
    do
    {
        StreamedTexture* const texture = g_streamedTextureCursor->second;
        const uint32_t count = static_cast<uint32_t>(texture->entityUsers.count) + texture->attachmentUsers.count;
        if (count && texture->mipAsset)
        {
            users += count;
            if (users >= 150 && g_streamedTextureCursor != start)
                return;
            const float level =
                StreamedTexture_GetWantedLevels(texture, g_viewportEyes, static_cast<float>(texture->mipAsset->levelCount));
            const float levels = static_cast<float>(texture->mipAsset->levelCount);
            // The Xbox rounds to nearest with fctid, after adding just under a half.
            if (static_cast<float>(std::llrint(level + 0.49999999)) >= levels ||
                (texture->flags & kStreamedTextureWanted))
            {
                texture->flags |= kStreamedTextureNear;
                StreamedTexture_RequestLoad(texture);
            }
            else if (static_cast<float>(std::llrint(level + 0.1 + 0.49999999)) < levels)
            {
                const uint8_t flags = texture->flags;
                texture->flags = static_cast<uint8_t>(flags & ~kStreamedTextureNear);
                if (!(flags & kStreamedTextureInCell))
                    StreamedTexture_QueueTopRelease(texture);
            }
        }
        if (++g_streamedTextureCursor == g_streamedTextures.end())
            g_streamedTextureCursor = g_streamedTextures.begin();
    } while (g_streamedTextureCursor != start);
}

// 0x822DA088. Takes a block for the texture, keys it by id and names its top "<base>top".
void StreamedTexture_Create(uint32_t id, const char* base, ModelTextureBinding* entry)
{
    g_hasTextureCursor = 0;
    BlockPool* const pool = g_streamedTexturePool;
    StreamedTexture* texture = nullptr;
    if (pool->freeCount > 0)
        texture = reinterpret_cast<StreamedTexture*>(pool->free[--pool->freeCount]);
    g_streamedTextures.insert({id, texture});
    entry->streamedTexture = texture;
    InlineArray_Init(&texture->entityUsers, sizeof(StreamedTextureUser), 1, 0); // 8 bytes on the Xbox
    InlineArray_Init(&texture->attachmentUsers, sizeof(StreamedTextureAttachmentUser), 1, 0); // 8 bytes on the Xbox
    texture->nameId = id;
    texture->topAsset = nullptr;
    texture->userCount = 1;
    texture->mipAsset = nullptr;
    texture->mipRecord = nullptr;
    texture->topRecord = nullptr;
    texture->flags = static_cast<uint8_t>((texture->flags & 1) | kStreamedTextureMipsStale);
    char top[128];
    String_Printf(top, sizeof(top), "%s%s", base, "top");
    texture->topId = AssetId_FromName(top, 0);
}

// 0x822DA1A0. Loads "<base>mip" into the texture, with the request or at once.
void StreamedTexture_RequestMips(const char* base, LoadAssetRequest* request, StreamedTexture* texture)
{
    char mip[128];
    String_Printf(mip, sizeof(mip), "%s%s", base, "mip");
    texture->mipId = AssetId_FromName(mip, 0);
    if (request)
    {
        auto* load = static_cast<StreamedTextureLoad*>(Mem_Alloc(sizeof(StreamedTextureLoad)));
        load->texture = texture;
        load->isTop = 0;
        load->poolBlock = nullptr;
        ++g_textureLoadsInFlight;
        Asset_Request(&texture->mipId, reinterpret_cast<void**>(&texture->mipAsset), 3, request, 1,
                      StreamedTexture_OnRequestDone, load);
    }
    else
    {
        texture->mipAsset = static_cast<TextureAsset*>(Asset_Get(&texture->mipId, 0));
    }
}

// 0x822DA270. Null when no texture has the id.
StreamedTexture* StreamedTextures_Find(uint32_t id)
{
    const auto found = g_streamedTextures.find(id);
    return found == g_streamedTextures.end() ? nullptr : found->second;
}

// 0x822112A0. The mip levels a texel scale wants at a distance, for a viewport's Camera_LodScaleSquared.
float StreamedTexture_LevelsAtDistance(float scale, float distance, float texelScale)
{
    float squared = distance * distance;
    if (!(squared >= 1e-5f))
        squared = 1e-5f;
    return Math_FastLog2((1.0f / squared) * (1.0f / texelScale) * scale + 1.0f) * 0.5f + 1.0f;
}

// 0x82211308. Releases every streamed texture's loaded top, clearing its near and in-cell bits, and forgets the
// viewports' grid cells.
void StreamedTextures_ReleaseTops()
{
    ScopedRecursiveLock lock(&g_streamedTextureLock);
    for (const auto& entry : g_streamedTextures)
    {
        StreamedTexture* const texture = entry.second;
        if (!texture->topAsset)
            continue;
        const bool queued = (texture->flags & kStreamedTextureTopQueued) != 0;
        texture->flags &= 0x3F;
        if (queued)
            StreamedTexture_RemoveFromReleaseQueue(texture);
        texture->topRecord->levelCount = 0;
        Asset_Release(texture->topAsset);
        texture->topAsset = nullptr;
    }
    g_viewportGridCells[0] = nullptr;
    g_viewportGridCells[1] = nullptr;
    g_leftGridCell = nullptr;
}

// 0x822DA310
void ModelAttachments_AddTextureUsers(ModelInstance* model)
{
    for (int32_t a = 0; a < model->attachmentCount; ++a)
    {
        ModelInstanceAttachment* const attachment = &model->attachments[a];
        ModelInstance* const part = attachment->instance;
        if (!part)
            continue;
        const RenderGraph* const graph = GraphOfModel(part->asset);
        const ModelTextureBinding* const entries = EntriesOfModel(part->asset);
        for (int32_t i = 0; i < graph->textureCount; ++i)
        {
            StreamedTexture* const texture = entries[i].streamedTexture;
            if (!entries[i].isTop || !texture)
                continue;
            auto* const user = static_cast<StreamedTextureAttachmentUser*>(InlineArray_Push(&texture->attachmentUsers));
            user->attachment = attachment;
            user->textureIndex = static_cast<uint16_t>(i);
        }
        ModelAttachments_AddTextureUsers(part);
    }
}

// 0x822DA3D8
void ModelAttachments_RemoveTextureUsers(ModelInstance* model)
{
    for (int32_t a = 0; a < model->attachmentCount; ++a)
    {
        const ModelInstanceAttachment* const attachment = &model->attachments[a];
        ModelInstance* const part = attachment->instance;
        if (!part)
            continue;
        const RenderGraph* const graph = GraphOfModel(part->asset);
        const ModelTextureBinding* const entries = EntriesOfModel(part->asset);
        for (int32_t i = 0; i < graph->textureCount; ++i)
        {
            StreamedTexture* const texture = entries[i].streamedTexture;
            if (!entries[i].isTop || !texture)
                continue;
            for (auto* user = InlineArray_Begin<StreamedTextureAttachmentUser>(texture->attachmentUsers);
                 user < InlineArray_End<StreamedTextureAttachmentUser>(texture->attachmentUsers); ++user)
            {
                if (user->attachment == attachment)
                {
                    InlineArray_Remove(&texture->attachmentUsers, user);
                    break;
                }
            }
        }
        ModelAttachments_RemoveTextureUsers(part);
    }
}

// 0x822DA4C0
void RenderGraph_GetTextureLoadSphere(const RenderGraph* graph, int32_t index, float levels, const Matrix44* world,
                            Vec4* centre, float* radius)
{
    const ModelTextureBounds* const bounds = RenderGraph_GetTextureBounds(graph, index);
    const Matrix44& m = *world;
    const float x = bounds->centre[0];
    const float y = bounds->centre[1];
    const float z = bounds->centre[2];
    *centre = Vec4{x * m.r[0].x + y * m.r[1].x + z * m.r[2].x + m.r[3].x,
                   x * m.r[0].y + y * m.r[1].y + z * m.r[2].y + m.r[3].y,
                   x * m.r[0].z + y * m.r[1].z + z * m.r[2].z + m.r[3].z,
                   x * m.r[0].w + y * m.r[1].w + z * m.r[2].w + m.r[3].w};
    if (std::fabs(bounds->texelScale) <= 1e-5f)
    {
        *radius = 0.0f;
        return;
    }
    float farthest = 0.0f;
    for (int32_t viewport = 0; viewport < 2; ++viewport)
    {
        if (g_viewportCameras[viewport])
            farthest =
                std::max(farthest, Texture_GetDistanceForMips(g_viewportLodScales[viewport], levels, bounds->texelScale));
    }
    *radius = farthest + bounds->radius;
}

// 0x822DA9A0
void WorldTextureStreaming_AddAttachments(ModelInstance* model, WorldTextureStreaming* block)
{
    constexpr uint32_t kPlaced = 0x80000000; // placed at levelCount alone, so it can't go in the grid
    for (int32_t a = 0; a < model->attachmentCount; ++a)
    {
        ModelInstanceAttachment* const attachment = &model->attachments[a];
        ModelInstance* const part = attachment->instance;
        if (!part)
            continue;
        const RenderGraph* const graph = GraphOfModel(part->asset);
        const ModelTextureBinding* const entries = EntriesOfModel(part->asset);
        for (int32_t i = 0; i < graph->textureCount; ++i)
        {
            StreamedTexture* const texture = entries[i].streamedTexture;
            if (!entries[i].isTop || !texture)
                continue;
            if (attachment->flags & kPlaced)
            {
                ScopedRecursiveLock lock(&g_streamedTextureLock);
                auto* const user = static_cast<StreamedTextureAttachmentUser*>(InlineArray_Push(&texture->attachmentUsers));
                user->attachment = attachment;
                user->textureIndex = static_cast<uint16_t>(i);
                continue;
            }
            for (int32_t j = 0; j < static_cast<int32_t>(attachment->lastFrame - attachment->firstFrame) + 1; ++j)
            {
                const Matrix44 frame = attachment->firstFrame[j];
                Vec4 centre{};
                float radius = 0.0f;
                RenderGraph_GetTextureLoadSphere(part->renderGraph->graph, i, static_cast<float>(texture->mipAsset->levelCount), &frame,
                                       &centre, &radius);
                WorldGrid_AddTexture(&block->grid, texture, centre, radius);
            }
        }
        WorldTextureStreaming_AddAttachments(part, block);
    }
}

// 0x822DA610. The mip levels the model's texture at index wants: the most any viewport's camera asks for, from
// its distance to the texture's sphere placed by world; 999999 when a camera is in a sphere.
float ModelInstance_GetWantedTextureLevels(ModelInstance* model, uint32_t index, const Matrix44* world, const Vec4* cameras)
{
    const auto* const bounds =
        reinterpret_cast<const ModelTextureBounds*>(Caff_Pointer(model->renderGraph->graph->textureBounds)) + index;
    const Matrix44& m = *world;
    const float x = bounds->centre[0];
    const float y = bounds->centre[1];
    const float z = bounds->centre[2];
    const Vec4 centre{x * m.r[0].x + y * m.r[1].x + z * m.r[2].x + m.r[3].x,
                      x * m.r[0].y + y * m.r[1].y + z * m.r[2].y + m.r[3].y,
                      x * m.r[0].z + y * m.r[1].z + z * m.r[2].z + m.r[3].z, 0.0f};
    if (!(std::fabs(bounds->texelScale) >= 1e-5f))
        return 0.0f;
    float best = 0.0f;
    for (int32_t viewport = 0; viewport < 2; ++viewport)
    {
        const float dx = centre.x - cameras[viewport].x;
        const float dy = centre.y - cameras[viewport].y;
        const float dz = centre.z - cameras[viewport].z;
        // 0x82211438 gets radius on the Xbox.
        float gap = std::sqrt(dx * dx + dy * dy + dz * dz) - bounds->radius;
        if (-gap >= 0.0f)
            gap = 0.0f;
        if (gap <= 1e-5f)
            return 999999.0f;
        if (g_viewportCameras[viewport])
            best = std::max(best, StreamedTexture_LevelsAtDistance(g_viewportLodScales[viewport], gap, bounds->texelScale));
    }
    return best;
}

// 0x822DA7F0. The most mip levels the texture's users want, stopping once that passes levels.
float StreamedTexture_GetWantedLevels(StreamedTexture* texture, const Vec4* cameras, float levels)
{
    float best = 0.0f;
    for (auto* user = InlineArray_Begin<StreamedTextureUser>(texture->entityUsers);
         user < InlineArray_End<StreamedTextureUser>(texture->entityUsers); ++user)
    {
        const Matrix44 world = user->entity->transform;
        auto* const model = reinterpret_cast<ModelInstance*>(user->entity->model);
        best = std::max(best, ModelInstance_GetWantedTextureLevels(model, user->textureIndex, &world, cameras));
        if (best > levels)
            return best;
    }
    for (auto* entry = InlineArray_Begin<StreamedTextureAttachmentUser>(texture->attachmentUsers);
         entry < InlineArray_End<StreamedTextureAttachmentUser>(texture->attachmentUsers); ++entry)
    {
        const ModelInstanceAttachment* const attachment = entry->attachment;
        ModelInstance* const model = attachment->instance;
        for (int32_t i = 0; i < attachment->lastFrame - attachment->firstFrame + 1; ++i)
        {
            Matrix44 world;
            if (attachment->flags & 0x80000000u)
            {
                world = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
                world.r[3] = Vec4{attachment->centre.x, attachment->centre.y, attachment->centre.z, 1.0f};
            }
            else
            {
                world = attachment->firstFrame[i];
            }
            best = std::max(best, ModelInstance_GetWantedTextureLevels(model, entry->textureIndex, &world, cameras));
            if (best > levels)
                return best;
        }
    }
    return best;
}

// 0x822DAB48. How many bytes the texture's top takes, from the mip record; kinds 1, 3 and 6 give 0.
void StreamedTexture_ComputeDataSize(const StreamedTexture* texture, uint32_t* size)
{
    if (size)
        *size = 0;
    const TextureAsset* record = texture->mipAsset;
    switch (record->kind)
    {
    case 0:
        XGSetTextureHeader(record->width, record->height, record->levelCount, 0, record->format, 0, 0, 0, 0, nullptr, size,
                           nullptr);
        break;
    case 2:
        XGSetCubeTextureHeader(record->width, record->levelCount, 0, record->format, 1, 0, 0, nullptr, size,
                                      nullptr);
        break;
    case 4:
    {
        const uint32_t* const widths = CaffAt<const uint32_t>(record->frameWidths);
        const uint32_t* const heights = CaffAt<const uint32_t>(record->frameHeights);
        const uint32_t* const levels = CaffAt<const uint32_t>(record->frameLevelCounts);
        for (uint32_t i = 0; i < record->frameCount; ++i)
        {
            uint32_t baseSize = 0;
            uint32_t mipSize = 0;
            XGSetTextureHeader(widths[i], heights[i], levels[i], 0, texture->mipAsset->format, 0, 0, 0, 0, nullptr,
                               &baseSize, &mipSize);
            if (size)
                *size += baseSize;
        }
        break;
    }
    case 5:
        XGSetArrayTextureHeader(record->width, record->height, record->frameCount, record->levelCount, 0,
                                           record->format, 0, 0, 0, 0, nullptr, size, nullptr);
        break;
    default:
        break;
    }
}

// 0x822DACE0. Starts loading the top into a texture pool block, unless it's loaded, loading, stale or not
// wanted; nothing happens when the pool is full.
void StreamedTexture_RequestLoad(StreamedTexture* texture)
{
    if (texture->topAsset || (texture->flags & kStreamedTextureNoTop) || (texture->flags & kStreamedTextureMipsStale) ||
        (texture->flags & kStreamedTextureTopLoading))
        return;
    auto* load = static_cast<StreamedTextureLoad*>(Mem_Alloc(sizeof(StreamedTextureLoad)));
    load->isTop = 1;
    load->texture = texture;
    load->poolBlock = nullptr;
    uint32_t size;
    StreamedTexture_ComputeDataSize(texture, &size);
    if (static_cast<int32_t>(size) > 0)
    {
        load->poolBlock = TexturePools_Alloc(size, (texture->flags & kStreamedTextureWanted) != 0);
        if (!load->poolBlock)
        {
            Mem_Free(load);
            return;
        }
    }
    texture->flags |= kStreamedTextureTopLoading;
    ++g_textureLoadsInFlight;
    Asset_Request(&texture->topId, &texture->topAsset, 3, nullptr, 1, StreamedTexture_OnRequestDone, load);
}

// 0x822DAE80. Advances the flush count and releases the tops queued four flushes ago.
void StreamedTexture_FlushReleaseQueue()
{
    ++g_textureFlushCount;
    RingQueue* const queue = g_textureReleaseQueue;
    while (const auto* front = reinterpret_cast<const StreamedTextureRequest*>(RingQueue_Front(queue)))
    {
        if (front->releaseFlush != g_textureFlushCount)
            break;
        StreamedTexture* texture = front->texture;
        Asset_Release(texture->topAsset);
        texture->topAsset = nullptr;
        texture->flags &= ~kStreamedTextureTopQueued;
        RingQueue_PopFront(queue);
    }
}

// 0x822DAFA8. Takes the texture off the release queue, cycling the queue once to keep the others' order.
void StreamedTexture_RemoveFromReleaseQueue(StreamedTexture* texture)
{
    RingQueue* const queue = g_textureReleaseQueue;
    if (RingQueue_Front(queue) && (texture->flags & kStreamedTextureTopQueued))
    {
        StreamedTexture* const first = reinterpret_cast<StreamedTextureRequest*>(RingQueue_Front(queue))->texture;
        if (first == texture)
        {
            RingQueue_PopFront(queue);
        }
        else
        {
            do
            {
                const StreamedTextureRequest entry = *reinterpret_cast<StreamedTextureRequest*>(RingQueue_Front(queue));
                RingQueue_PopFront(queue);
                if (entry.texture != texture)
                    *reinterpret_cast<StreamedTextureRequest*>(RingQueue_PushBack(queue)) = entry;
            } while (reinterpret_cast<StreamedTextureRequest*>(RingQueue_Front(queue))->texture != first);
        }
    }
    texture->flags &= ~kStreamedTextureTopQueued;
}

// 0x822DB158. Releases what the texture holds, unkeys it and gives its block back.
void StreamedTexture_Free(StreamedTexture* texture)
{
    g_hasTextureCursor = 0;
    StreamedTexture_RemoveFromReleaseQueue(texture);
    if (texture->topAsset)
    {
        texture->topRecord->levelCount = 0;
        Asset_Release(texture->topAsset);
        texture->topAsset = nullptr;
    }
    if (texture->topRecord)
        Mem_Free(texture->topRecord);
    if (texture->mipRecord)
        Mem_Free(texture->mipRecord);
    if (texture->mipAsset)
    {
        Asset_Release(texture->mipAsset);
        texture->mipAsset = nullptr;
    }
    texture->entityUsers.end = texture->entityUsers.data;
    texture->entityUsers.count = 0;
    InlineArray_Free(&texture->entityUsers);
    texture->attachmentUsers.end = texture->attachmentUsers.data;
    texture->attachmentUsers.count = 0;
    InlineArray_Free(&texture->attachmentUsers);
    g_streamedTextures.erase(texture->nameId);
    BlockPool* const pool = g_streamedTexturePool;
    pool->free[pool->freeCount++] = reinterpret_cast<uint8_t*>(texture);
}

namespace
{
// The block with texel (x, y). The Xbox's are tiled (0x822DC370) with their bytes swapped in pairs; the port's
// textures have rows of blocks in PC byte order.
const uint8_t* DxtBlock(const uint8_t* blocks, int32_t width, int32_t x, int32_t y, size_t blockSize)
{
    return blocks + (static_cast<size_t>(y >> 2) * ((width + 3) >> 2) + (x >> 2)) * blockSize;
}
} // namespace

// 0x822DBC70. The alpha of texel (x, y) in DXT5 blocks.
uint8_t Texture_SampleDxt5Alpha(const uint8_t* blocks, int32_t width, int32_t x, int32_t y)
{
    const uint8_t* const block = DxtBlock(blocks, width, x, y, 16);
    uint64_t bits = 0;
    std::memcpy(&bits, block + 2, 6);
    const uint32_t index = static_cast<uint32_t>(bits >> (((y & 3) * 4 + (x & 3)) * 3)) & 7;
    const uint32_t firstAlpha = block[0];
    const uint32_t secondAlpha = block[1];
    if (index == 0)
        return static_cast<uint8_t>(firstAlpha);
    if (index == 1)
        return static_cast<uint8_t>(secondAlpha);
    if (firstAlpha > secondAlpha)
        return static_cast<uint8_t>(((8 - index) * firstAlpha + (index - 1) * secondAlpha) / 7);
    if (index >= 6)
        return index == 6 ? 0 : 0xFF;
    return static_cast<uint8_t>(((6 - index) * firstAlpha + (index - 1) * secondAlpha) / 5);
}

namespace
{
// Texel (x, y) of a DXT colour block as 0xFFRRGGBB: two 565 colours, then a byte a row. The first colour not above
// the second gives the three-colour palette, its fourth entry white.
uint32_t DecodeDxtColor(const uint8_t* block, int32_t x, int32_t y)
{
    const uint32_t c0 = static_cast<uint32_t>(block[1]) << 8 | block[0];
    const uint32_t c1 = static_cast<uint32_t>(block[3]) << 8 | block[2];
    uint8_t palette[4][3] = {
        {static_cast<uint8_t>((c0 >> 8) & 0xF8), static_cast<uint8_t>((c0 >> 3) & 0xFC),
         static_cast<uint8_t>((c0 & 0x1F) << 3)},
        {static_cast<uint8_t>((c1 >> 8) & 0xF8), static_cast<uint8_t>((c1 >> 3) & 0xFC),
         static_cast<uint8_t>((c1 & 0x1F) << 3)},
    };
    for (int32_t channel = 0; channel < 3; ++channel)
    {
        const int32_t a = palette[0][channel];
        const int32_t b = palette[1][channel];
        if (c0 > c1)
        {
            palette[2][channel] = static_cast<uint8_t>((2 * a + b + 1) / 3);
            palette[3][channel] = static_cast<uint8_t>((2 * b + a + 1) / 3);
        }
        else
        {
            palette[2][channel] = static_cast<uint8_t>((a + b + 1) >> 1);
            palette[3][channel] = 0xFF;
        }
    }
    const uint32_t index = (block[4 + (y & 3)] >> ((x & 3) * 2)) & 3;
    return 0xFF000000u | static_cast<uint32_t>(palette[index][0]) << 16 | static_cast<uint32_t>(palette[index][1]) << 8 |
           palette[index][2];
}
} // namespace

// 0x822DBD98. Texel (x, y) of DXT1 blocks.
uint32_t Texture_SampleDxt1Color(const uint8_t* blocks, int32_t width, int32_t x, int32_t y)
{
    return DecodeDxtColor(DxtBlock(blocks, width, x, y, 8), x, y);
}

// 0x822DC170. Texel (x, y) of DXT5 blocks, whose colour half is the block's second 8 bytes.
uint32_t Texture_SampleDxt5Color(const uint8_t* blocks, int32_t width, int32_t x, int32_t y)
{
    return DecodeDxtColor(DxtBlock(blocks, width, x, y, 16) + 8, x, y);
}

// 0x822DBF98. Texture_SampleDxt5Color on row 0.
uint32_t Texture_SampleDxt5FirstRow(const uint8_t* blocks, int32_t width, int32_t x)
{
    return DecodeDxtColor(DxtBlock(blocks, width, x, 0, 16) + 8, x, 0);
}
