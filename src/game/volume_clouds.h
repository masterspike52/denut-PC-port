#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"

struct D3DDevice;
struct D3DTexture;
struct D3DVertexBuffer;
struct GameWorld;
struct VolumeClouds;

// 208 bytes from Mem_Alloc: a cloud VolumeClouds_AddCloud adds; the sizes are a box's.
struct VolumeClouds_124
{
    uint8_t unk00[0x10];
    float driftX; // 0x10, a random offset within driftRange either way
    float unk14;  // 0
    float driftZ; // 0x18, likewise
    uint8_t unk1C[4];
    Matrix44 transform; // 0x20
    float centreX;      // 0x60
    uint8_t unk64[4];
    float centreZ; // 0x68
    float rangeX;  // 0x6C
    uint8_t unk70[4];
    float rangeZ;      // 0x74
    float halfSize[3]; // 0x78, half the size
    float sizeLength;  // 0x84, the size's length
    float unk88;       // 0x88
    float fade;        // 0x8C, 0
    float life;        // 0x90, random between lifeMin and lifeMax
    float lifeMin;     // 0x94
    float lifeMax;     // 0x98
    float startTime;   // 0x9C
    float unkA0;       // 0xA0, startTime again
    float driftRange;  // 0xA4
    D3DVertexBuffer* vertexBuffers[3]; // 0xA8, 2560 bytes each
    D3DTexture* texture;       // 0xB4, the D3DX texture
    D3DTexture* secondTexture; // 0xB8, a second D3DX one, or null
    D3DTexture* shadowTexture; // 0xBC, a texture asset's, or null
    D3DTexture* normalTexture; // 0xC0, the clouds' normal map
    VolumeClouds_124* next; // 0xC4, the next
    uint8_t unkC8[8];
};

// 144 bytes from Mem_Alloc: a cloud ScriptCommand_World_helper_8232FCA0 adds.
struct VolumeClouds_128
{
    Matrix44 transform; // 0x00
    float startArea[4]; // 0x40, the x and z the cloud starts over around, then how far either way
    float halfWidth;    // 0x50, half the width
    float halfHeight;   // 0x54, half the height
    float fade;         // 0x58, its fade, 0 to 1
    float life;         // 0x5C, its life, random between lifeMin and lifeMax
    float lifeMin;      // 0x60
    float lifeMax;      // 0x64
    float startTime;    // 0x68, the world time it started
    float lastMoveTime; // 0x6C, the world time it last moved
    float driftX;       // 0x70, its x drift, a random value within driftRange either way
    float unk74;        // 0
    float driftZ;       // 0x78, its z drift, likewise
    uint8_t unk7C[4];
    float driftRange;    // 0x80
    D3DTexture* shadowTexture; // 0x84, a texture asset's, or null
    VolumeClouds_128* next; // 0x88, the next
    uint8_t unk8C[4];
};

void VolumeClouds_Init(VolumeClouds* clouds);                                            // 0x8232FEB8
void VolumeClouds_Shutdown(VolumeClouds* clouds); // 0x823306A8, releases what VolumeClouds_Init made
D3DTexture* VolumeClouds_GetCachedTexture(VolumeClouds* clouds, const AssetId* id);      // 0x82330CB0
D3DTexture* ScriptCommand_World_helper_82330BE8(VolumeClouds* clouds, const AssetId* id); // 0x82330BE8
VolumeClouds_124* VolumeClouds_AddCloud(VolumeClouds* clouds, const AssetId* id, const AssetId* secondId,
                                        const AssetId* shadowId, const Matrix44* transform, float f1, float f2, float f3,
                                        float f4, float f5, float f6, float f7, float f8, float f9, float f10,
                                        float f11, float f12); // 0x8232F900
VolumeClouds_128* ScriptCommand_World_helper_8232FCA0(VolumeClouds* clouds, const AssetId* id,
                                                      const Matrix44* transform, float f1, float f2, float f3,
                                                      float f4, float f5, float f6, float f7, float f8, float f9,
                                                      float f10); // 0x8232FCA0
void DataRef_helper_82330A80(VolumeClouds_128* cloud, float time); // 0x82330A80
void VolumeClouds_Render(D3DDevice* device, VolumeClouds* clouds, const Matrix44* view,
                         const Matrix44* projection); // 0x82330D70
void VolumeClouds_UpdateAndRender(D3DDevice* device, GameWorld* world, const Matrix44* view,
                                  const Matrix44* projection); // 0x8232F7C8
