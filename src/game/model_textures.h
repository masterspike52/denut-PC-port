#pragma once

#include <cstdint>

class LoadAssetRequest;
struct Entity;
struct IoResult;
struct Matrix44;
struct ModelAsset;
struct ModelAsset_10_54;
struct ModelAsset_10_60;
struct ModelInstance;
struct StreamedTexture;
struct WorldTextureStreaming;
struct Vec4;

extern uint8_t g_gridCellToggles[2]; // 0x82E294C4, per viewport, flipped each time its camera enters a new grid cell

// What a streamed texture's load passes its callback, 12 bytes on the Xbox.
struct StreamedTextureLoad
{
    int32_t isTop;            // 0x00, set for the top's load, clear for the mip's
    StreamedTexture* texture; // 0x04
    void* poolBlock;          // 0x08, a texture pool block the top's load holds
};

void World_util_helper_822D7AE0(ModelAsset* model);                             // 0x822D7AE0
void World_util_822D7BA0(ModelAsset* model);                                    // 0x822D7BA0
void ModelRenderGraph_Bind(void* chunk, void** out, LoadAssetRequest* request); // 0x822D7ED0
void ModelRenderGraph_FinishTextures(void* chunk, ModelAsset_10_60* entries);  // 0x822D8078
void ModelAsset_ReleaseTextures(void* chunk, ModelAsset_10_60* entries);       // 0x822D8198
void ModelTexture_BindByName(const char* name, uint32_t* slot, ModelAsset_10_60* entry,
                             LoadAssetRequest* request);                       // 0x822D8FA0
void StreamedTexture_Bind(ModelAsset_10_60* entry, uint32_t* slot);           // 0x822D90F0
void entityMindPlayer_util_822D96B0(ModelAsset* model, int32_t load);          // 0x822D96B0
void World_PrepareForLoad();                                                   // 0x822D9838
void TextureName_Split(const char* name, char* base, int32_t* isMip, int32_t* isTop); // 0x822D98A8
void StreamedTexture_OnRequestDone(IoResult* result, void* userData);      // 0x822D99D8
void StreamedTexture_OnLoaded(StreamedTextureLoad* load, uint32_t status); // 0x822D99E8
void Texture_OnRequestDone(IoResult* result, void* userData);              // 0x822D9B68
bool World_Update_helper_822D9B98(WorldTextureStreaming* block);           // 0x822D9B98
struct WorldGrid;
void Level_Destroy_helper_822D86F0(WorldGrid* grid); // 0x822D86F0, empties the grid
// Splits the box into the grid's cells, all empty.
void avatar_HandleMessage_callback_helper(WorldGrid* grid, const Vec4* min, const Vec4* max); // 0x822D8458
// Lists the texture in each cell the sphere's box touches.
void avatar_shared_822D8A50(WorldGrid* grid, const StreamedTexture* texture, const Vec4& centre,
                            float radius);                                     // 0x822D8A50
uint32_t avatar_HandleMessage_callback(void* world);                           // 0x822D91F8, a thread
// The entity's streamed textures get and lose it as a user; the world's scenery is put in the grid instead.
void avatar_HandleMessage_helper_822D9400(Entity* entity);                     // 0x822D9400
void avatar_HandleMessage_helper_822D9590(Entity* entity, WorldTextureStreaming* block); // 0x822D9590
void avatar_HandleMessage_helper_822DA310(ModelInstance* model);               // 0x822DA310, attachments as users
void avatar_HandleMessage_helper_822DA3D8(ModelInstance* model);               // 0x822DA3D8, and out again
// Where the graph's texture at index needs all its levels: a sphere, of radius 0 when it never does.
void avatar_shared_822DA4C0(const ModelAsset_10_54* graph, int32_t index, float levels, const Matrix44* world,
                            Vec4* centre, float* radius);                      // 0x822DA4C0
void avatar_HandleMessage_callback_helper_822DA9A0(ModelInstance* model,
                                                   WorldTextureStreaming* block); // 0x822DA9A0
void World_Update_helper_822D9E38();                                           // 0x822D9E38
float World_Update_helper_822DA610(ModelInstance* model, uint32_t index, const Matrix44* world,
                                   const Vec4* cameras);                       // 0x822DA610
float World_Update_helper_822DA7F0(StreamedTexture* texture, const Vec4* cameras, float levels); // 0x822DA7F0
float World_Update_helper_822112A0(float scale, float distance, float texelScale); // 0x822112A0
void World_util_82211308(); // 0x82211308, releases every loaded top
void StreamedTexture_Create(uint32_t id, const char* base, ModelAsset_10_60* entry); // 0x822DA088
void StreamedTexture_RequestMips(const char* base, LoadAssetRequest* request,
                                 StreamedTexture* texture);                    // 0x822DA1A0
StreamedTexture* StreamedTextures_Find(uint32_t id);                           // 0x822DA270
void StreamedTexture_ComputeDataSize(const StreamedTexture* texture, uint32_t* size); // 0x822DAB48
void StreamedTexture_RequestLoad(StreamedTexture* texture);                    // 0x822DACE0
void StreamedTexture_FlushReleaseQueue();                                      // 0x822DAE80
void StreamedTexture_RemoveFromReleaseQueue(StreamedTexture* texture);         // 0x822DAFA8
void StreamedTexture_Free(StreamedTexture* texture);                           // 0x822DB158
uint8_t Texture_SampleDxt5Alpha(const uint8_t* blocks, int32_t width, int32_t x, int32_t y); // 0x822DBC70
uint32_t Texture_SampleDxt1Color(const uint8_t* blocks, int32_t width, int32_t x, int32_t y); // 0x822DBD98, 0xFFRRGGBB
uint32_t Texture_SampleDxt5Color(const uint8_t* blocks, int32_t width, int32_t x, int32_t y); // 0x822DC170, 0xFFRRGGBB
uint32_t Common_util_helper_822DBF98(const uint8_t* blocks, int32_t width, int32_t x);       // 0x822DBF98
