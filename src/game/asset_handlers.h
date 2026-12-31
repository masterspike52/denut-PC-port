#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/io/file_manager.h"
#include "game/text.h"

// 0x82DE94F0. The types given handlers, in registration order; nothing reads it.
struct AssetTypeSlot
{
    uint8_t used;
    uint32_t type;
};
extern AssetTypeSlot g_assetTypeSlots[kAssetTypeHandlerCount];

// Loaded asset data keeps the Xbox layout: pointer fields are 32-bit Caff addresses.
// An anim table asset; entries points at the entries after the header once loaded.
struct AnimTableAsset
{
    uint32_t entryCount; // 0x00, how many entries
    uint32_t entries;    // 0x04
};

// One of a cutscene's 48-byte tracks.
struct CutsceneTrack
{
    AssetId model;  // 0x00, the params' modelId; 0x4FD29F1 doubles the object's radiusScale
    AssetId vehicleBlueprint;  // 0x04, this to thirdRider go to the cutscene player's spawn callback
    AssetId rider;  // 0x08, an objparams'
    uint32_t secondRider; // 0x0C
    uint32_t thirdRider; // 0x10
    float actorOffset[3]; // 0x14, a position, likewise
    float suspensionShare;    // 0x20, likewise
    uint32_t animation; // 0x24, its anim
    float scale;    // 0x28, its scale; outside 0 to 1000 it's 1
    uint8_t actorId;  // 0x2C, the id Cutscene_FindActorIndex matches
    uint8_t trackFlags;  // 0x2D, flags: 1 sets the params' unkE8 to 2 unless spawned with 2, 2 goes to the callback
    uint8_t unk2E[2];
};
static_assert(sizeof(CutsceneTrack) == 0x30);

struct CutsceneAsset
{
    uint16_t cameraFrameCount; // 0x00, how many frames the cameras are keyed at
    uint8_t cameraCount;       // 0x02, how many cameras; the last is the one played
    uint8_t trackCount;        // 0x03, the number of tracks
    float length;              // 0x04, its length
    uint32_t cameras;          // 0x08, the cameras, 148 bytes each
    uint32_t tracks;           // 0x0C, the tracks
};

// A texture asset, as TextureResource_D3DTexture reads it.
struct TextureAsset
{
    uint8_t unk00[0x18];
    uint32_t format; // 0x18, the D3D format
    int32_t kind;    // 0x1C, its kind: 4 keeps a list of textures, 6 none
    uint8_t unk20[4];
    uint16_t width;     // 0x24, the width
    uint16_t height;    // 0x26, the height
    uint32_t baseData;  // 0x28, the address of its first level, or in the port 0 when another asset has it
    uint32_t mipData;   // 0x2C, that of the levels after it; in the port 0 without any, not 0xFFFFFFFF
    uint8_t levelCount; // 0x30, the levels
    uint8_t unk31[3];
    uint32_t textureHeader; // 0x34, the D3D texture, or for kind 4 the list whose first entry is used
    uint32_t frameCount;    // 0x38, for kinds 4 and 5 how many frames it has, for kind 3 its depth
    // Kind 4 only: per-frame arrays of what baseData and mipData have, width, height and levels.
    uint32_t frameBaseData;    // 0x3C
    uint32_t frameMipData;     // 0x40
    uint32_t frameWidths;      // 0x44
    uint32_t frameHeights;     // 0x48
    uint32_t frameLevelCounts; // 0x4C
    uint8_t framesPerSecond;   // 0x50, kind 4's frames per second
};

// A model's texture list chunk (chunk 7).
struct ModelTextureList
{
    uint32_t count;
    uint32_t textures;   // 0x04, the textures, replaced by loaded assets where textureIds has an id
    uint32_t textureIds; // 0x08, per texture, an AssetId address or 0
};

constexpr int kModelChunkSlots = 24;
constexpr int kModelRenderGraphSlot = 21; // chunk 30

// What ModelAsset_OnLoad allocates for a model, 100 bytes on the Xbox: chunks by slot, then a render graph block.
struct ModelChunks
{
    void* chunks[kModelChunkSlots];
    void* renderGraph; // 0x60, filled by ModelRenderGraph_Bind and freed on unload
};

// One entry of a model's chunk table.
struct ModelChunkEntry
{
    uint32_t id;
    uint32_t address; // 0x04, the chunk's address
};

struct ModelAsset
{
    uint32_t chunkTable; // 0x00, the ModelChunkEntry table's address
    uint32_t chunkCount; // 0x04, its entry count
    uint32_t modelFlags; // 0x08, flags: 2 and 4 set two of an avatar's drawFlags
    uint8_t unk0C[4];
    uint32_t parts; // 0x10, its ModelChunks
};

void* Model_FindChunk(ModelAsset* model, uint32_t id);

// hkReferencedObject; only what the game touches.
class HavokReferencedObject
{
public:
    virtual ~HavokReferencedObject() = default;
    virtual void vf1() = 0;
    virtual void vf2() = 0;
    virtual void vf3() = 0;
    virtual void OnBeforeRelease() = 0; // called on every object before any reference is dropped

    uint16_t memSizeAndFlags; // 0 for an asset's objects, which only go with what owns them
    int16_t referenceCount;
};

// hkReferencedObject::removeReference, inlined on the Xbox.
inline void HavokReferencedObject_RemoveReference(HavokReferencedObject* object)
{
    if (object->memSizeAndFlags && --object->referenceCount == 0)
        delete object;
}

// An entry of a Havok asset's chunk table.
struct HavokAssetChunk
{
    uint32_t type;
    uint32_t data; // the chunk's address
};

struct HavokAsset
{
    uint32_t chunkTable;    // 0x00, the HavokAssetChunk table's address
    uint32_t chunkCount;    // 0x04, its entry count
    uint32_t mainObject;    // 0x08, an object deleted on unload when loaderKind is 2
    int32_t loaderKind;     // 0x0C, which loader filled mainObject
    uint32_t physicsData;   // 0x10, the physics chunk's first contents, an hkpPhysicsData
    uint32_t loadedObjects; // 0x14, an Array of the HavokReferencedObject pointers the loaders made
    uint32_t physicsSystem; // 0x18, the physics chunk's second contents, an hkpPhysicsSystem
};

// Where a chunk had a Havok packfile, it has the text physics::BuildObjects makes the same objects from.
// Chunk 3: a shape's text, or shapeCount of them at textOffsets offsets from text.
struct HavokShapesChunk
{
    uint32_t text;           // 0x00, the first text
    uint32_t textSize;       // 0x04, its size, for a single shape
    uint32_t blockShapes;    // 0x08, a BlockShapeRecord for each shape
    int32_t shapeCount;      // 0x0C, the shape count
    uint32_t textOffsets;    // 0x10, each text's offset
    uint32_t textSizes;      // 0x14, each text's size
    uint32_t massProperties; // 0x18, the HavokMassProperties HavokShapesChunk_GetMassProperties scales by a mass
};

// Chunks 0 and 1: a mesh's text and the data its first subpart is pointed at.
struct HavokMeshChunk
{
    uint32_t text;              // 0x00, the text
    uint32_t textSize;          // 0x04, its size
    uint32_t indices;           // 0x08, the subpart's indices, of 16 bits
    uint32_t indexCount;        // 0x0C, their count
    uint32_t vertices;          // 0x10, the subpart's vertices, of three floats
    uint32_t vertexCount;       // 0x14, their count
    uint32_t triangleMaterials; // 0x18, the subpart's materialIndices, a byte for each triangle
    uint32_t materials;         // 0x1C, the subpart's materials, HavokMeshMaterial entries; 0 for none
    uint32_t materialCount;     // 0x20, chunk 1's is the subpart's materialCount
    uint32_t builtMesh;         // 0x24, port only: what physics::BuildMesh made of the mesh; 0 for a small one
    uint32_t builtMeshSize;     // 0x28, its size
    uint8_t unk2C[4];
    float volume; // 0x30, chunk 1's volume
    uint8_t unk34[0xC];
    float centerOfMass[4];     // 0x40, its centre of mass
    float inertiaTensor[3][4]; // 0x50, and its inertia tensor for a mass of 1
};

// Chunks 4 and 6: one text, and for chunk 6 a second one.
struct HavokPackfileChunk
{
    uint32_t text;           // 0x00, the text
    uint32_t textSize;       // 0x04, its size
    uint32_t systemText;     // 0x08, chunk 6's second text
    uint32_t systemTextSize; // 0x0C, its size
};

// Chunk 5: a text, then three lists of numbers.
struct HavokRagdollChunk
{
    uint32_t text;     // 0x00, the text
    uint32_t textSize; // 0x04, its size
    uint32_t unk08;    // 0x08
    uint32_t unk0C;    // 0x0C, their count
    uint32_t unk10;    // 0x10
    uint32_t unk14;    // 0x14, their count
    uint32_t unk18;    // 0x18
    uint32_t unk1C;    // 0x1C, their count
};

// A callout is a chain of records nextOffset bytes apart; the last has hasNext clear and holds an asset to load.
struct CalloutRecord
{
    uint16_t nextOffset; // 0x00, the offset to the next record
    uint8_t unk02[2];
    uint16_t hasNext; // 0x04, nonzero while another record follows
    uint8_t unk06[0x42];
    AssetId assetId;      // 0x48
    uint32_t loadedAsset; // 0x4C, the loaded asset
};

// A loctext asset; offsets in it become addresses on load.
struct LocTextEntry
{
    uint32_t name;     // 0x00, the key's name
    uint16_t nameHash; // 0x04, LocTextReader_HashName of the name
    uint16_t stringId; // 0x06, the string's id in the table
};
struct LocTextAsset
{
    uint32_t stringTable; // 0x00, the string table
    uint32_t entries;     // 0x04, entryCount LocTextEntry records
    uint16_t entryCount;  // 0x08
};

void AssetType_SetHandlers(uint32_t type, decltype(AssetTypeHandler::onLoaded) onLoaded,
                           decltype(AssetTypeHandler::onFinished) onFinished,
                           decltype(AssetTypeHandler::onReleased) onReleased); // 0x82299C00
void ResourceTypes_Register();                                                  // 0x822BB500

class AssetKey;
class LoadAssetRequest;
void AnimAsset_OnLoad(IoResult* result, void* userData, LoadAssetRequest* request);      // 0x822D6240
void AnimTableAsset_OnLoad(IoResult* result, void* userData, LoadAssetRequest* request); // 0x82283618
void TextureAsset_OnLoad(IoResult* result, void* userData, LoadAssetRequest* request);   // 0x822DBBA8
struct D3DTexture;
void TextureResource_D3DTexture(const TextureAsset* texture, D3DTexture** out);          // 0x8224C908
uint32_t TextureAsset_GetFrameCount(const TextureAsset* texture); // 0x821C3A78, frameCount for kinds 4 and 5, else 1
uint8_t TextureAsset_GetFramesPerSecond(const TextureAsset* texture); // 0x821BF578, kind 4's framesPerSecond, else 0
uint32_t TextureAsset_GetFrameAt(const TextureAsset* texture, float time); // 0x821C39E0, the frame at the time
struct D3DDevice;
void TextureResource_BindToSampler(const TextureAsset* texture, uint32_t sampler, D3DDevice* device); // 0x822DBBB8
void TextureResource_BindSubTextureToSampler(const TextureAsset* texture, uint32_t sampler, int32_t frame,
                                             D3DDevice* device); // 0x822DBC18
void TextureResource_Init(void* unk, const TextureAsset* texture);                        // 0x82BC4B88
// Which levels to paint in a colour of their own, as a debug aid: 0 none, 1 the first, 2 all.
int32_t TextureResource_GetMipPaintMode();                                                    // 0x82BC5988
void TextureResource_PaintMips(const TextureAsset* asset, int32_t which);      // 0x82BC64F8, paints them
uint32_t TextureResource_RecordSize(const TextureAsset* texture);                         // 0x82BC5468
void TextureResource_TakeMipLevels(TextureAsset* texture, const TextureAsset* from);      // 0x82BC54C0
void ModelAsset_OnLoad(IoResult* result, void* userData, LoadAssetRequest* request);     // 0x822D77C0
void ModelVertexData_Init(void* chunk);                                                  // 0x822D76A8
void ModelAsset_OnFinish(IoResult* result, void* userData);                              // 0x822D7A10
void ModelAsset_OnUnload(void* data, AssetKey* key);                                     // 0x822D7A38
void HavokAsset_OnLoad(IoResult* result, void* userData, LoadAssetRequest* request);     // 0x822D6708
void HavokAsset_OnUnload(void* data, AssetKey* key);                                     // 0x822D6780
HavokShapesChunk* HavokAsset_FindShapesChunk(HavokAsset* asset);                               // 0x82257208, chunk 3
struct HavokMassProperties;
void HavokShapesChunk_GetMassProperties(const HavokShapesChunk* chunk, HavokMassProperties* out, float mass); // 0x822D6C98
HavokPackfileChunk* HavokAsset_FindPackfileChunk(HavokAsset* asset);                    // port-only: chunk 4, inlined
void HavokPackfileChunk_GetMassProperties(const HavokPackfileChunk* chunk, HavokMassProperties* out, float mass); // 0x822D71C0
HavokMeshChunk* HavokAsset_FindMeshChunk(HavokAsset* asset);                             // 0x822D69A0, chunk 1
HavokPackfileChunk* HavokAsset_FindPhysicsChunk(HavokAsset* asset);                      // 0x822D6950, chunk 6
void HavokAsset_LoadShapes(HavokAsset* asset);                                           // 0x822D69F0
void HavokAsset_LoadMesh(HavokAsset* asset);                                             // 0x822D73E0
void HavokAsset_LoadSingleShape(HavokAsset* asset);                                           // 0x822D7248
void HavokAsset_LoadPackfileChunk(HavokAsset* asset);                                    // 0x822D7070
void HavokAsset_LoadPhysics(HavokAsset* asset);                                          // 0x822D6D20
void* HavokAsset_LoadChunk5Packfile(HavokAsset* asset);                                  // 0x822D6F48
void* HavokAsset_LoadMeshChunkShape(HavokAsset* asset, const HavokMeshChunk* chunk);     // 0x822D7548
void CutsceneAsset_OnLoad(IoResult* result, void* userData, LoadAssetRequest* request);  // 0x822D63A8
void CutsceneAsset_OnUnload(void* data, AssetKey* key);                                  // 0x82265260
void FontAsset_OnLoad(IoResult* result, void* userData, LoadAssetRequest* request);      // 0x822D6568
void LocTextAsset_OnLoad(IoResult* result, void* userData, LoadAssetRequest* request);   // 0x822D7760
void CalloutAsset_OnLoad(IoResult* result, void* userData, LoadAssetRequest* request);   // 0x822D62E8
void CalloutAsset_OnUnload(void* data, AssetKey* key);                                   // 0x822D6340
