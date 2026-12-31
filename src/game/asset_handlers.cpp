#include "game/asset_handlers.h"

#include <atomic>
#include <cstring>
#include <string_view>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/io/io_command.h"
#include "core/memory.h"
#include "game/anim_codec.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/model_textures.h"
#include "libraries/d3d.h"
#include "libraries/havok.h"
#include "physics/built_mesh.h"
#include "physics/description.h"

AssetTypeSlot g_assetTypeSlots[kAssetTypeHandlerCount]; // 0x82DE94F0

namespace
{
constexpr const char* kAnimType = "anim";

// The chunk id ModelAsset_OnLoad looks up for each ModelChunks slot.
constexpr uint32_t kModelChunkIds[kModelChunkSlots] = {
    11, 7, 16, 19, 18, 5, 8, 3, 37, 2, 4, 27, 32, 25, 31, 17, 22, 23, 35, 26, 1, 30, 6, 10,
};
constexpr int kModelTextureSlot = 1;     // chunk 7
constexpr int kModelVertexDataSlot = 22;  // chunk 6

template <typename T>
T* AssetData(IoResult* result)
{
    return static_cast<T*>(result->buffer.load(std::memory_order_acquire));
}

template <typename T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

CalloutRecord* LastCalloutRecord(void* data)
{
    auto* record = static_cast<CalloutRecord*>(data);
    while (record->hasNext)
        record = reinterpret_cast<CalloutRecord*>(reinterpret_cast<uint8_t*>(record) + record->nextOffset);
    return record;
}

// Port only: the record keeps a 32-bit address, so the load stores it here instead of through outData.
void CalloutAsset_OnAssetLoaded(IoResult* result, void* userData)
{
    if (!result->status)
        static_cast<CalloutRecord*>(userData)->loadedAsset = Caff_Address(result->buffer.load(std::memory_order_acquire));
}

void RemoveReference(HavokReferencedObject* object)
{
    HavokReferencedObject_RemoveReference(object);
}

// 0x824E3AD0, which also stands in as a load handler.
void LoadedNothing(IoResult*, void*, LoadAssetRequest*)
{
}

// 0x824E3AD0 and 0x826FABA8
void ReleasedNothing(void*, AssetKey*)
{
}

// 0x824E3AD0
void FinishedNothing(IoResult*, void*)
{
}
} // namespace

// 0x82299C00. A type is recorded in the first slot whose type is still 0.
void AssetType_SetHandlers(uint32_t type, decltype(AssetTypeHandler::onLoaded) onLoaded,
                           decltype(AssetTypeHandler::onFinished) onFinished,
                           decltype(AssetTypeHandler::onReleased) onReleased)
{
    for (AssetTypeSlot& slot : g_assetTypeSlots)
    {
        if (!slot.type)
        {
            slot.used = 1;
            slot.type = type;
            break;
        }
    }
    AssetTypeHandler& handler = g_fileManager->handlers[type];
    handler.onLoaded = onLoaded;
    handler.onFinished = onFinished;
    handler.onReleased = onReleased;
}

// 0x822BB500. The Xbox leaves onFinished in r5 between calls, so only models and callouts get one.
void ResourceTypes_Register()
{
    AssetType_SetHandlers(AssetType_Anim, AnimAsset_OnLoad, nullptr, ReleasedNothing);
    AssetType_SetHandlers(AssetType_AnimTable, AnimTableAsset_OnLoad, nullptr, ReleasedNothing);
    AssetType_SetHandlers(AssetType_Texture, TextureAsset_OnLoad, nullptr, ReleasedNothing);
    AssetType_SetHandlers(AssetType_Model, ModelAsset_OnLoad, ModelAsset_OnFinish, ModelAsset_OnUnload);
    AssetType_SetHandlers(AssetType_ModelExtras, ModelAsset_OnLoad, ModelAsset_OnFinish, ModelAsset_OnUnload);
    AssetType_SetHandlers(AssetType_AccessoryModel, ModelAsset_OnLoad, ModelAsset_OnFinish, ModelAsset_OnUnload);
    AssetType_SetHandlers(AssetType_Havok, HavokAsset_OnLoad, nullptr, HavokAsset_OnUnload);
    AssetType_SetHandlers(AssetType_Cutscene, CutsceneAsset_OnLoad, nullptr, CutsceneAsset_OnUnload);
    AssetType_SetHandlers(AssetType_Font, FontAsset_OnLoad, nullptr, ReleasedNothing);
    AssetType_SetHandlers(AssetType_LocText, LocTextAsset_OnLoad, nullptr, ReleasedNothing);
    AssetType_SetHandlers(AssetType_Callout, CalloutAsset_OnLoad, FinishedNothing, CalloutAsset_OnUnload);
    AssetType_SetHandlers(AssetType_XCueList, nullptr, nullptr, nullptr);
    AssetType_SetHandlers(AssetType_LuaScript, LoadedNothing, nullptr, ReleasedNothing);
    AssetType_SetHandlers(AssetType_VertexShader, LoadedNothing, nullptr, ReleasedNothing);
    AssetType_SetHandlers(AssetType_PixelShader, LoadedNothing, nullptr, ReleasedNothing);
}

// 0x822D6240
void AnimAsset_OnLoad(IoResult* result, void*, LoadAssetRequest*)
{
    Animation_Init(kAnimType, AssetData<void>(result));
}

// 0x82283618
void AnimTableAsset_OnLoad(IoResult* result, void*, LoadAssetRequest*)
{
    auto* table = AssetData<AnimTableAsset>(result);
    if (!table->entries && table->entryCount)
        table->entries = Caff_Address(table + 1);
}

// 0x822DBBA8
void TextureAsset_OnLoad(IoResult* result, void*, LoadAssetRequest*)
{
    TextureResource_Init(nullptr, AssetData<TextureAsset>(result));
}

// 0x8224C908. A kind 6 texture leaves out as it was.
void TextureResource_D3DTexture(const TextureAsset* texture, D3DTexture** out)
{
    if (texture->kind == 6)
        return;
    uint32_t address = texture->textureHeader;
    if (texture->kind == 4)
        address = *CaffAt<uint32_t>(address);
    *out = CaffAt<D3DTexture>(address);
}

// 0x821C3A78
uint32_t TextureAsset_GetFrameCount(const TextureAsset* texture)
{
    return texture->kind == 4 || texture->kind == 5 ? texture->frameCount : 1;
}

// 0x821BF578
uint8_t TextureAsset_GetFramesPerSecond(const TextureAsset* texture)
{
    return texture->kind == 4 ? texture->framesPerSecond : 0;
}

// 0x821C39E0. A frame count that's 0 as a byte divides by zero on the Xbox; frame 0 is given here.
uint32_t TextureAsset_GetFrameAt(const TextureAsset* texture, float time)
{
    const float rate = static_cast<float>(TextureAsset_GetFramesPerSecond(texture));
    if (rate == 0.0f)
        return 0;
    const uint8_t frames = static_cast<uint8_t>(TextureAsset_GetFrameCount(texture));
    const uint32_t frame = static_cast<uint32_t>(static_cast<int64_t>(rate * time));
    return frames ? frame % frames : 0;
}

// 0x822DBBB8. A kind 6 texture binds whatever was on the Xbox's stack; null is bound here.
void TextureResource_BindToSampler(const TextureAsset* texture, uint32_t sampler, D3DDevice* device)
{
    D3DTexture* d3dTexture = nullptr;
    TextureResource_D3DTexture(texture, &d3dTexture);
    D3DDevice_SetTexture(device, sampler, d3dTexture, (1ull << 63) >> (sampler + 32));
}

// 0x822DBC18. Binds the frame's texture header; kind 6 as above. The Xbox steps from the first one, as its headers sit
// one after another, where the port follows kind 4's list and has nothing else with a header a frame.
void TextureResource_BindSubTextureToSampler(const TextureAsset* texture, uint32_t sampler, int32_t frame,
                                             D3DDevice* device)
{
    D3DTexture* d3dTexture = nullptr;
    TextureResource_D3DTexture(texture, &d3dTexture);
    if (texture->kind == 4)
        d3dTexture = CaffAt<D3DTexture>(CaffAt<const uint32_t>(texture->textureHeader)[frame]);
    D3DDevice_SetTexture(device, sampler, d3dTexture, (1ull << 63) >> (sampler + 32));
}

// 0x82BC4B88. The Xbox fills the asset's D3D texture headers first, which the port's loader has done already
// (assets/textures.h). Paints the texture's levels if that's asked for.
void TextureResource_Init(void*, const TextureAsset* texture)
{
    if (const int32_t which = TextureResource_GetMipPaintMode())
        TextureResource_PaintMips(texture, which);
}

// 0x82BC5468. The Xbox size of the texture's record for its kind; 0 for kinds 1 and 6.
uint32_t TextureResource_RecordSize(const TextureAsset* texture)
{
    switch (texture->kind)
    {
    case 0:
    case 2:
    case 5:
        return 0x3C;
    case 3:
        return 0x40;
    case 4:
        return 0x54;
    default:
        return 0;
    }
}

// 0x82BC54C0. Points the record's headers at its own base data with the mip data and level counts of from;
// a record without levels, or of kind 3, is left alone.
void TextureResource_TakeMipLevels(TextureAsset* texture, const TextureAsset* from)
{
    if (!texture->levelCount)
        return;
    switch (texture->kind)
    {
    case 0:
    case 2:
    case 5:
        D3DTexture_TakeMips(CaffAt<D3DTexture>(texture->textureHeader), CaffAt<const D3DTexture>(from->textureHeader));
        break;
    case 4:
    {
        const uint32_t* const headers = CaffAt<const uint32_t>(texture->textureHeader);
        const uint32_t* const fromHeaders = CaffAt<const uint32_t>(from->textureHeader);
        const uint32_t* const fromLevels = CaffAt<const uint32_t>(from->frameLevelCounts);
        uint32_t* const levels = CaffAt<uint32_t>(texture->frameLevelCounts);
        for (uint32_t i = 0; i < texture->frameCount; ++i)
        {
            D3DTexture_TakeMips(CaffAt<D3DTexture>(headers[i]), CaffAt<const D3DTexture>(fromHeaders[i]));
            levels[i] = fromLevels[i];
        }
        break;
    }
    default:
        return;
    }
    texture->levelCount = from->levelCount;
}

// 0x822D7770. Returns null when the model has no chunk with that id.
void* Model_FindChunk(ModelAsset* model, uint32_t id)
{
    const auto* entries = CaffAt<const ModelChunkEntry>(model->chunkTable);
    for (uint32_t i = 0; i < model->chunkCount; ++i)
    {
        if (entries[i].id == id)
            return CaffAt<void>(entries[i].address);
    }
    return nullptr;
}

namespace
{
// A vertex buffer's description in a model's vertex data; the top 3 bits of kindWord are its kind.
struct ModelVertexBufferDesc
{
    uint32_t kindWord; // 0x00
    uint8_t unk04[0x14];
    uint32_t baseAddress; // 0x18, its base address
    int32_t sizeInBytes;  // 0x1C, its size in bytes
};

// One of the vertex data chunk's entries, 40 bytes on the Xbox.
struct ModelVertexDataEntry
{
    uint32_t sourceObject;        // 0x00, the address of an object with the description's address at 0xC
    int32_t unk04;                // set for kind 6
    D3DVertexBuffer vertexBuffer; // 0x08, the header built here
    uint8_t unk20[0x20 - sizeof(D3DVertexBuffer)]; // the rest of the Xbox's header
};
static_assert(sizeof(ModelVertexDataEntry) == 0x28);

// The vertex data chunk (chunk 6).
struct ModelVertexData
{
    int32_t count;
    uint32_t entries; // 0x04, the address of the entries
};
}

// 0x822D76A8. Builds a vertex buffer header for each entry, its size rounded up to 4 bytes.
void ModelVertexData_Init(void* chunk)
{
    const auto* data = static_cast<const ModelVertexData*>(chunk);
    auto* entries = CaffAt<ModelVertexDataEntry>(data->entries);
    for (int32_t i = 0; i < data->count; ++i)
    {
        ModelVertexDataEntry& entry = entries[i];
        const auto* desc = CaffAt<const ModelVertexBufferDesc>(CaffAt<const uint32_t>(entry.sourceObject)[3]);
        int32_t size = desc->sizeInBytes;
        const int32_t remainder = size % 4;
        if (remainder > 0)
            size = size - remainder + 4;
        else if (remainder < 0)
            size -= remainder;
        const uint32_t kind = desc->kindWord >> 29;
        XGSetVertexBufferHeader(static_cast<uint32_t>(size), 0, 0, desc->baseAddress, &entry.vertexBuffer);
        entry.unk04 = kind == 6;
    }
}

// 0x822D77C0. Indexes the model's chunks and loads the textures it names by id.
void ModelAsset_OnLoad(IoResult* result, void*, LoadAssetRequest* request)
{
    auto* model = AssetData<ModelAsset>(result);
    auto* chunks = static_cast<ModelChunks*>(Mem_Alloc(sizeof(ModelChunks)));
    model->parts = Caff_Address(chunks);
    for (int slot = 0; slot < kModelChunkSlots; ++slot)
        chunks->chunks[slot] = Model_FindChunk(model, kModelChunkIds[slot]);

    if (auto* list = static_cast<ModelTextureList*>(chunks->chunks[kModelTextureSlot]))
    {
        for (uint32_t i = 0; i < list->count; ++i)
        {
            uint32_t* textures = CaffAt<uint32_t>(list->textures);
            const uint32_t* ids = CaffAt<uint32_t>(list->textureIds);
            if (ids && ids[i])
                textures[i] = Caff_Address(Asset_Get(CaffAt<const AssetId>(ids[i]), 0));
            else
                TextureResource_Init(nullptr, CaffAt<TextureAsset>(textures[i]));
        }
    }
    if (chunks->chunks[kModelRenderGraphSlot])
        ModelRenderGraph_Bind(chunks->chunks[kModelRenderGraphSlot], &chunks->renderGraph, request);
    if (chunks->chunks[kModelVertexDataSlot])
        ModelVertexData_Init(chunks->chunks[kModelVertexDataSlot]);
}

// 0x822D7A10
void ModelAsset_OnFinish(IoResult* result, void*)
{
    auto* chunks = CaffAt<ModelChunks>(AssetData<ModelAsset>(result)->parts);
    if (chunks->chunks[kModelRenderGraphSlot])
        ModelRenderGraph_FinishTextures(chunks->chunks[kModelRenderGraphSlot],
                                        static_cast<ModelTextureBinding*>(chunks->renderGraph));
}

// 0x822D7A38. Releases the textures loaded by id, then the chunk index.
void ModelAsset_OnUnload(void* data, AssetKey*)
{
    auto* chunks = CaffAt<ModelChunks>(static_cast<ModelAsset*>(data)->parts);
    if (chunks->chunks[kModelRenderGraphSlot])
        ModelAsset_ReleaseTextures(chunks->chunks[kModelRenderGraphSlot],
                                   static_cast<ModelTextureBinding*>(chunks->renderGraph));
    if (auto* list = static_cast<ModelTextureList*>(chunks->chunks[kModelTextureSlot]))
    {
        for (uint32_t i = 0; i < list->count; ++i)
        {
            const uint32_t* ids = CaffAt<uint32_t>(list->textureIds);
            if (ids && ids[i])
                Asset_Release(CaffAt<void>(CaffAt<uint32_t>(list->textures)[i]));
        }
    }
    if (chunks->renderGraph)
        Mem_Free(chunks->renderGraph);
    Mem_Free(chunks);
}

// 0x822D6708
void HavokAsset_OnLoad(IoResult* result, void*, LoadAssetRequest*)
{
    auto* asset = AssetData<HavokAsset>(result);
    asset->mainObject = 0;
    asset->loaderKind = 0;
    asset->physicsData = 0;
    asset->loadedObjects = Caff_Address(Array_Create(sizeof(HavokReferencedObject*), 4));
    asset->physicsSystem = 0;
    HavokAsset_LoadShapes(asset);
    HavokAsset_LoadMesh(asset);
    HavokAsset_LoadSingleShape(asset);
    HavokAsset_LoadPackfileChunk(asset);
    HavokAsset_LoadPhysics(asset);
}

// 0x822D6780. Every object gets OnBeforeRelease, then each drops two references.
void HavokAsset_OnUnload(void* data, AssetKey*)
{
    auto* asset = static_cast<HavokAsset*>(data);
    if (asset->loaderKind == 2)
        delete CaffAt<HavokReferencedObject>(asset->mainObject);

    auto* objects = CaffAt<Array>(asset->loadedObjects);
    auto** begin = reinterpret_cast<HavokReferencedObject**>(objects->begin);
    auto** end = reinterpret_cast<HavokReferencedObject**>(objects->end);
    for (auto** it = begin; it < end; ++it)
        (*it)->OnBeforeRelease();
    for (auto** it = begin; it < end; ++it)
    {
        RemoveReference(*it);
        RemoveReference(*it);
    }
    Mem_Free(objects);
    asset->loadedObjects = 0;
}

namespace
{
// The chunk table search each finder inlines.
template <typename T>
T* FindHavokChunk(HavokAsset* asset, uint32_t type)
{
    const auto* chunks = CaffAt<HavokAssetChunk>(asset->chunkTable);
    for (uint32_t i = 0; i < asset->chunkCount; ++i)
    {
        if (chunks[i].type == type)
            return CaffAt<T>(chunks[i].data);
    }
    return nullptr;
}

void ScaleMassProperties(const HavokMassProperties* source, HavokMassProperties* out, float mass)
{
    out->volume = source->volume;
    out->centerOfMass = source->centerOfMass;
    out->mass = mass;
    for (int i = 0; i < 3; ++i)
    {
        const Vec4& row = source->inertiaTensor[i];
        out->inertiaTensor[i] = Vec4{row.x * mass, row.y * mass, row.z * mass, row.w * mass};
    }
}

// hkReferencedObject::addReference, inlined on the Xbox.
void AddReference(HavokReferencedObject* object)
{
    if (object->memSizeAndFlags)
        ++object->referenceCount;
}

void PushOwner(HavokAsset* asset, HavokReferencedObject* owner)
{
    auto* objects = CaffAt<Array>(asset->loadedObjects);
    *static_cast<HavokReferencedObject**>(Array_Push(&objects)) = owner;
    asset->loadedObjects = Caff_Address(objects);
}

// Makes the objects a text of the asset describes, keeps them in its list with two references and gives what the rest
// are for. Null when that can't be done or isn't of the type asked for.
void* LoadObjects(HavokAsset* asset, uint32_t text, uint32_t size, std::string_view type = {})
{
    physics::BuiltObjects built;
    LoadingScreen_RunBeside([&] { built = physics::BuildObjects(Caff_Pointer(text), size, type); });
    if (!built.owner)
        return nullptr;
    AddReference(built.owner);
    PushOwner(asset, built.owner);
    return built.contents;
}

// Points the contents' first triangles, if any, at the chunk's data; materials is their materialCount when it has some.
void PointSubpart(void* contents, const HavokMeshChunk* chunk, uint16_t materials)
{
    HavokTrianglesSubpart* const subpart = contents ? physics::FirstTriangles(contents) : nullptr;
    if (!subpart)
        return;
    if (chunk->builtMesh)
        physics::KeepMesh(Caff_Pointer(chunk->builtMesh), chunk->builtMeshSize);
    subpart->vertices = CaffAt<const float>(chunk->vertices);
    subpart->indices = CaffAt<const uint16_t>(chunk->indices);
    if (chunk->materials)
    {
        subpart->materialCount = materials;
        subpart->materials = CaffAt<const HavokMeshMaterial>(chunk->materials);
        subpart->materialIndices = CaffAt<const uint8_t>(chunk->triangleMaterials);
        subpart->materialIndexStride = 1;
        subpart->materialStride = sizeof(HavokMeshMaterial);
    }
    else
    {
        subpart->materials = nullptr;
        subpart->materialIndices = nullptr;
        subpart->materialCount = 1;
        subpart->materialIndexStride = 0;
        subpart->materialStride = 0;
    }
    subpart->materialIndexKind = 1;
}
} // namespace

// 0x82257208
HavokShapesChunk* HavokAsset_FindShapesChunk(HavokAsset* asset)
{
    return FindHavokChunk<HavokShapesChunk>(asset, 3);
}

// 0x822D6C98. The chunk's mass properties with that mass; the Xbox scales the inertia by it through
// hkMatrix3_mulColumnsComponentwise.
void HavokShapesChunk_GetMassProperties(const HavokShapesChunk* chunk, HavokMassProperties* out, float mass)
{
    ScaleMassProperties(reinterpret_cast<const HavokMassProperties*>(Caff_Pointer(chunk->massProperties)), out, mass);
}

HavokPackfileChunk* HavokAsset_FindPackfileChunk(HavokAsset* asset)
{
    return FindHavokChunk<HavokPackfileChunk>(asset, 4);
}

// 0x822D71C0. The same for chunk 4, whose mass properties follow its four words.
void HavokPackfileChunk_GetMassProperties(const HavokPackfileChunk* chunk, HavokMassProperties* out, float mass)
{
    ScaleMassProperties(reinterpret_cast<const HavokMassProperties*>(chunk + 1), out, mass);
}

// 0x822D69A0
HavokMeshChunk* HavokAsset_FindMeshChunk(HavokAsset* asset)
{
    return FindHavokChunk<HavokMeshChunk>(asset, 1);
}

// 0x822D6950
HavokPackfileChunk* HavokAsset_FindPhysicsChunk(HavokAsset* asset)
{
    return FindHavokChunk<HavokPackfileChunk>(asset, 6);
}

// 0x822D69F0. Several shapes become one list shape; the Xbox hands it any it failed to load unset.
void HavokAsset_LoadShapes(HavokAsset* asset)
{
    constexpr std::string_view kType = "convexHull";
    HavokShapesChunk* const chunk = HavokAsset_FindShapesChunk(asset);
    if (!chunk)
        return;

    if (chunk->shapeCount == 1)
    {
        asset->loaderKind = 1;
        asset->mainObject = Caff_Address(LoadObjects(asset, chunk->text, chunk->textSize, kType));
        return;
    }

    asset->loaderKind = 2;
    const int32_t count = chunk->shapeCount;
    const auto* offsets = CaffAt<uint32_t>(chunk->textOffsets);
    const auto* sizes = CaffAt<uint32_t>(chunk->textSizes);
    const uint32_t bytes = static_cast<uint32_t>(count) > 0x3FFFFFFF
                               ? 0xFFFFFFFFu
                               : static_cast<uint32_t>(count * sizeof(HavokReferencedObject*));
    auto** shapes = static_cast<HavokReferencedObject**>(Mem_Alloc(bytes));
    for (int32_t i = 0; i < count; ++i)
        shapes[i] = static_cast<HavokReferencedObject*>(
            LoadObjects(asset, chunk->text + offsets[i], sizes[i], kType));

    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, 0x70, 39);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = 0x70;
    asset->mainObject = Caff_Address(hkpListShape_ctor(memory, shapes, count));
    for (int32_t i = 0; i < count; ++i)
        RemoveReference(shapes[i]);
    if (shapes)
        Mem_Free(shapes);
}

// 0x822D73E0
void HavokAsset_LoadMesh(HavokAsset* asset)
{
    HavokMeshChunk* const chunk = HavokAsset_FindMeshChunk(asset);
    if (!chunk)
        return;

    asset->loaderKind = 3;
    asset->mainObject = Caff_Address(HavokAsset_LoadMeshChunkShape(asset, chunk));
}

// 0x822D7248. Like HavokAsset_LoadMesh for chunk 0, whose contents are the shape itself.
void HavokAsset_LoadSingleShape(HavokAsset* asset)
{
    HavokMeshChunk* const chunk = FindHavokChunk<HavokMeshChunk>(asset, 0);
    if (!chunk)
        return;

    asset->loaderKind = 3;
    void* const contents = LoadObjects(asset, chunk->text, chunk->textSize);
    PointSubpart(contents, chunk, 128);
    asset->mainObject = Caff_Address(contents);
}

// 0x822D7070
void HavokAsset_LoadPackfileChunk(HavokAsset* asset)
{
    HavokPackfileChunk* const chunk = FindHavokChunk<HavokPackfileChunk>(asset, 4);
    if (!chunk)
        return;

    asset->loaderKind = 4;
    asset->mainObject = Caff_Address(LoadObjects(asset, chunk->text, chunk->textSize));
}

// 0x822D6D20. A mesh asset whose second physics contents have a body with property 0x2001 becomes kind 5.
void HavokAsset_LoadPhysics(HavokAsset* asset)
{
    HavokPackfileChunk* const chunk = HavokAsset_FindPhysicsChunk(asset);
    if (!chunk)
        return;

    if (chunk->textSize)
        asset->physicsData = Caff_Address(LoadObjects(asset, chunk->text, chunk->textSize, "physicsData"));
    if (!chunk->systemTextSize)
        return;

    asset->physicsSystem = Caff_Address(LoadObjects(asset, chunk->systemText, chunk->systemTextSize, "physicsSystem"));
    if (asset->loaderKind == 3 && asset->physicsSystem)
    {
        constexpr uint32_t kPropertyBreakablePart = 0x2001;
        int32_t count = 0;
        void** const bodies = HavokPhysicsSystem_Bodies(CaffAt<HavokReferencedObject>(asset->physicsSystem), &count);
        for (int32_t i = 0; i < count; ++i)
        {
            if (HavokEntity_HasProperty(bodies[i], kPropertyBreakablePart))
            {
                asset->loaderKind = 5;
                break;
            }
        }
    }
}

// 0x822D6F48. The contents of chunk 5, or null without one; their owner gets one reference, not two, which
// HavokAsset_FreeUnusedObjects drops.
void* HavokAsset_LoadChunk5Packfile(HavokAsset* asset)
{
    const HavokRagdollChunk* const chunk = FindHavokChunk<HavokRagdollChunk>(asset, 5);
    if (!chunk || !chunk->textSize)
        return nullptr;

    const physics::BuiltObjects built =
        physics::BuildObjects(Caff_Pointer(chunk->text), chunk->textSize, "container");
    if (!built.owner)
        return nullptr;
    PushOwner(asset, built.owner);
    return built.contents;
}

// 0x822D7548. The mesh chunk's shape, its first subpart pointed at the chunk's data; null when it doesn't load.
void* HavokAsset_LoadMeshChunkShape(HavokAsset* asset, const HavokMeshChunk* chunk)
{
    void* const contents = LoadObjects(asset, chunk->text, chunk->textSize);
    PointSubpart(contents, chunk, static_cast<uint16_t>(chunk->materialCount));
    return contents;
}

// 0x822D63A8
void CutsceneAsset_OnLoad(IoResult* result, void*, LoadAssetRequest*)
{
    auto* cutscene = AssetData<CutsceneAsset>(result);
    auto* tracks = CaffAt<CutsceneTrack>(cutscene->tracks);
    for (int i = 0; i < cutscene->trackCount; ++i)
        Animation_Init(kAnimType, CaffAt<void>(tracks[i].animation));
}

// 0x82265260. The Xbox hands each track's anim to a function that does nothing (0x824E3AD0).
void CutsceneAsset_OnUnload(void*, AssetKey*)
{
}

// 0x822D6568
void FontAsset_OnLoad(IoResult* result, void*, LoadAssetRequest*)
{
    TextureResource_Init(nullptr, CaffAt<TextureAsset>(AssetData<FontAsset>(result)->texture));
}

// 0x822D7760. Turns the offsets into addresses; the string table is little-endian in the file.
void LocTextAsset_OnLoad(IoResult* result, void*, LoadAssetRequest*)
{
    auto* text = AssetData<LocTextAsset>(result);
    const uint32_t base = Caff_Address(text);
    if (text->stringTable)
        text->stringTable += base;
    if (text->entries)
        text->entries += base;
    for (int i = 0; i < text->entryCount; ++i)
        CaffAt<LocTextEntry>(text->entries)[i].name += base;
    // The Xbox then byte-swaps the string table in place, which a little-endian PC doesn't need.
}

// 0x822D62E8
void CalloutAsset_OnLoad(IoResult* result, void*, LoadAssetRequest* request)
{
    CalloutRecord* record = LastCalloutRecord(AssetData<void>(result));
    if (record->assetId)
        Asset_Request(&record->assetId, nullptr, -1, request, 1, CalloutAsset_OnAssetLoaded, record);
    else
        record->loadedAsset = 0;
}

// 0x822D6340
void CalloutAsset_OnUnload(void* data, AssetKey*)
{
    CalloutRecord* record = LastCalloutRecord(data);
    if (record->loadedAsset)
    {
        std::atomic_thread_fence(std::memory_order_release);
        Asset_Release(CaffAt<void>(record->loadedAsset));
        record->loadedAsset = 0;
    }
}
