#pragma once

#include <cstdint>

#include "core/asset_id.h"

struct D3DPixelShader;
struct D3DTexture;
struct D3DVertexShader;
struct GameWorld;
struct TextureAsset;

// A decal of a WorldPartFE8_Entry's, 144 bytes from Mem_Alloc on the Xbox.
struct WorldPartFE8_Decal
{
    float worldRows[12];   // 0x00, its matrix's first three columns, as rows
    float inverseRows[12]; // 0x30, its axes with the translation taken through each
    float startTime;       // 0x60, the world time it starts at
    float lifetime;        // 0x64, how long it lasts
    float strength;        // 0x68, pixel constant 200's z at full fade
    float fadeInShare;     // 0x6C, the share of lifetime the fade takes to reach full
    float size[3];         // 0x70, its size
    uint8_t growsWithAge;  // 0x7C, set to grow x and z by its age
    uint8_t unk7D[3];
    float startGrowth;        // 0x80, the growth at its start
    WorldPartFE8_Decal* next; // 0x84, the next
};

// A shader pair a world's decals are drawn with, 40 bytes on the Xbox; type 1 and 2 are made on demand.
struct WorldPartFE8_Entry
{
    uint32_t type;                    // 0x00, its type
    WorldPartFE8_Decal* decals;       // 0x04, its decals, newest first
    D3DVertexShader* vertexShader;    // 0x08
    D3DPixelShader* pixelShader;      // 0x0C
    D3DTexture* texture;              // 0x10, textureAsset's texture
    D3DTexture* secondTexture;        // 0x14, secondTextureAsset's
    TextureAsset* textureAsset;       // 0x18
    TextureAsset* secondTextureAsset; // 0x1C
    int32_t decalCount;               // 0x20, the decal count; no more than 100 are added
    WorldPartFE8_Entry* next;         // 0x24, the next
};

struct D3DVertexBuffer;

// A set of spinning sprites script command 122 scatters through a world, 28 bytes from Mem_Alloc on the Xbox.
struct WorldPartFF0_Set
{
    void* lockedPlacements;           // 0x00, placementBuffer's data, as locked
    D3DVertexBuffer* placementBuffer; // 0x04, 40 bytes a sprite: its position, then 12 halves for its turn
    D3DVertexBuffer* cornerBuffer;    // 0x08, 32 bytes a sprite: its four corners and their texcoords, as halves
    TextureAsset* textureAsset;       // 0x0C, the first texture, bound to sampler 0
    TextureAsset* secondTextureAsset; // 0x10, the second, bound to sampler 1
    uint32_t spriteCount;             // 0x14, the sprite count
    WorldPartFF0_Set* next;           // 0x18, the next
};

// The assets WorldPartFE8_Init (0x82331598) looks up: type 1's shaders, then type 2's and its texture.
extern AssetId g_rippleDecalVertexShaderId; // fxVolumetricDecalRenderVertexShader
extern AssetId g_rippleDecalPixelShaderId;  // fxVolumetricDecalRenderRipplePixelShader
extern AssetId g_scorchDecalVertexShaderId; // fxVolumetricDecalRenderVertexShader
extern AssetId g_scorchDecalPixelShaderId;  // fxVolumetricDecalRenderBackgroundPixelShader
extern AssetId g_scorchMarkTextureId;       // fxScorchMarkTexture
extern D3DTexture g_unusedSceneCopyView; // Common_util_82208B50's memory seen as format 0x18280186; nothing reads it
// Looks up the decal assets, makes the cull shader and empties the entry list.
void WorldPartFE8_Init(GameWorld* world); // 0x82331598, given world+0xFE8 on the Xbox
void Level_Destroy_helper_82331950(WorldPartFE8_Entry* entry); // 0x82331950, frees it and its decals
struct WorldPartFF0;
void Level_Destroy_helper_82332388(WorldPartFF0* wind); // 0x82332388, releases its resources and sprite sets

WorldPartFE8_Entry* FnTable821007C8_util_82331788(GameWorld* world, const AssetId* vertexShader,
                                                  const AssetId* pixelShader, const AssetId* texture,
                                                  const AssetId* texture2, uint32_t type); // 0x82331788, event 79
WorldPartFE8_Entry* FnTable821007C8_80_helper(GameWorld* world, uint32_t type);      // 0x823316E8
void FnTable821007C8_util_821CE068(WorldPartFE8_Entry* entry, const float* matrix, float width, float height,
                                   float depth, float strength, float time, float lifetime, float fadeInShare, float startGrowth,
                                   uint8_t growsWithAge); // 0x821CE068, event 80
void FnTable821007C8_util_helper(uint32_t type, const float* matrix, float width, float height, float depth,
                                 float strength, float time, float lifetime, float fadeInShare, float startGrowth,
                                 uint8_t growsWithAge); // 0x821CDF70, records event 80
void Game_RenderFrame_helper_821FD6E0(GameWorld* world, int32_t viewport); // 0x821FD6E0
// Puts a set of count sprites first in the world's wind.spriteSets, each sized between minSize and maxSize.
void ScriptCommand_World_helper_82331C88(GameWorld* world, const AssetId* id, const AssetId* id2,
                                         uint32_t count, float minSize, float maxSize); // 0x82331C88
