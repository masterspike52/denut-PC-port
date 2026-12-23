#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/avatar.h"
#include "game/objects.h"

struct D3DTexture;
struct Entity;
struct ModelInstance;
struct ModelInstanceAttachment;
struct TextureAsset;
struct GameWorld;
struct WorldReverb;
struct TownsfolkSpots;

// The background class's params, 472 bytes.
struct BackgroundParams : AvatarParams
{
    AssetId modelList; // 0x1C0, a list of model ids, zero after the last; its model on it sets its skipsColourClear
    float boundsBelow; // 0x1C4, how far the world's bounds reach below its own
    float boundsAbove; // 0x1C8, and above them
    float tint[3];     // 0x1CC, its model's RenderGraphInstance::backgroundTint
};
static_assert(sizeof(BackgroundParams) == 0x1D8);

// A model's chunk slot 4: lines the banjobg class makes polylines of. The addresses are 32-bit ones.
struct BackgroundLinePoint
{
    float position[3]; // 0x00
    float angles[3];   // 0x0C, angles: the last's turn the y axis, length long, to where the line ends
    float yaw;         // 0x18, the yaw its point gets
    float length;      // 0x1C
    uint8_t unk20[4];
    uint32_t poleKind; // 0x24, the first point's go to the polyline's kind
    float unk28;       // 0x28, unk34
    float radius;      // 0x2C, and radius
};
static_assert(sizeof(BackgroundLinePoint) == 0x30);
struct BackgroundLine
{
    int32_t pointCount; // 0x00, the point count
    uint32_t pointsAddress; // 0x04, their address
};
struct BackgroundLines
{
    int32_t lineCount;     // 0x00, the count
    uint32_t linesAddress; // 0x04, the BackgroundLine array's address
};

// An entry of a model's chunk slot 15, which starts with their count: a box ScatterPatch entries fill.
struct BackgroundPatch
{
    AssetId itemModel; // 0x00, the model of the items
    uint8_t unk04[4];
    float low[3];      // 0x08, the low corner
    float high[3];     // 0x14, the high corner
    float itemSpacing; // 0x20, how far apart the items are
    uint8_t unk24[4];
    float unk28;          // 0x28
    float animationSpeed; // 0x2C
    float unk30;          // 0x30
    float jitter;         // 0x34, how far an item can be off its place, in itemSpacings
    AssetId heightTexture;           // 0x38, the L8 texture that gives the items' boxes their heights, or 0
    float minHeightScale;            // 0x3C, an item's least height scale
    float maxHeightScale;            // 0x40, and its most
    char placementTextureName[0x80]; // 0x44, less its number: the texture whose alpha says where items stand
};
static_assert(sizeof(BackgroundPatch) == 0xC4);

// Type 4: what a level stands on.
const AvatarClass* Background_GetClass();                               // 0x822BAC98
void Background_GetSize(ObjectSizes* sizes);                            // 0x822BAC80, the Xbox's own is 2784 bytes
int32_t Background_Init(Object* object, const ObjCreateParams* params); // 0x822BAD28
void Background_Destroy(Object* object);                                // 0x822BAF58
void Background_HandleMessage(Object* object, void* message);           // 0x821B3B20
void Background_Slot5(Entity* entity, GameWorld* world);                // 0x8221B9E0
void Background_Slot6(Entity* entity, GameWorld* world);                // 0x82260FA0
void Background_GetClass_callback_helper(Entity* entity,
                                         GameWorld* world); // 0x822BAF80, sets the world's bounds
// Whether the model is on the list the asset holds; false without the asset.
bool Background_GetClass_callback_helper_822BB230(const AssetId* model, const AssetId* list); // 0x822BB230

// Type 37.
const AvatarClass* Banjobg_GetClass();                     // 0x823D4B20
void Banjobg_HandleMessage(Object* object, void* message); // 0x821B3C28
int32_t Banjobg_GetClass_callback_helper_82541D70(
    Entity* entity); // 0x82541D70, its model's lines to polylines, 0 without any

// What its model has for the world it joins: patches, reverb zones and seat locators.
void Banjobg_GetClass_callback_helper_822BB328(Entity* entity, GameWorld* world); // 0x822BB328
// Adds the zones of the models attached to the model, and of theirs in turn.
void Banjobg_GetClass_callback_helper_82399778(WorldReverb* block, ModelInstance* model); // 0x82399778
// The chunk's patches, moved by offset, split so that none is over 16 items across. The Xbox takes &world->unk107C.
void Banjobg_GetClass_callback_helper_8238BC00(GameWorld* world, const void* patches, Entity* entity,
                                               const Vec4& offset); // 0x8238BC00
// Makes a world's scatterPatches entry of the part of the patch from low to high; 0 when no item stands in it.
int32_t Banjobg_GetClass_callback_helper_8238C358(GameWorld* world, const BackgroundPatch* patch,
                                                  Entity* entity, int32_t first, const Vec4& low, const Vec4& high,
                                                  const Vec4& offset); // 0x8238C358

// Over the texels of the texture's rectangle from low to high, u then v.
bool Texture_UvRectHasNonZeroAlpha(const float* low, const float* high, const TextureAsset* texture,
                                   const uint8_t* blocks); // 0x8238D2C0, for DXT5 alone
void Texture_UvRectMinMaxL8(const float* low, const float* high, const TextureAsset* texture, const uint8_t* texels,
                            float* min, float* max); // 0x8238D458, 0 to 1

// The spots of the model's SEATLOCATOR locators, moving with the attachment the model is on, or null.
void SeatLocators_RegisterForNode(TownsfolkSpots* spots, ModelInstance* model,
                                  ModelInstanceAttachment* attachment); // 0x82515408
// Those of the models attached to it, and of theirs in turn.
void SeatLocators_RegisterRecursive(TownsfolkSpots* spots, ModelInstance* model); // 0x82515510

// Three 4 by 4 textures: magenta, black and white.
extern D3DTexture* g_magentaTexture;
extern D3DTexture* g_blackTexture;
extern D3DTexture* g_whiteTexture;
void XOnlineStartup_helper_82BC6548();                                 // 0x82BC6548, makes them
void Banjobg_GetClass_callback_helper_82BC6538(D3DTexture** texture); // 0x82BC6538, the white one
