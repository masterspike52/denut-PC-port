#pragma once

#include <cstdint>

#include "core/math.h"

struct D3DDevice;
struct D3DSurface;
struct D3DTexture;
struct LevelWater;
struct LevelWater3C;
struct GameWorld;
struct RendererPlayer;

// Makes the sim's textures, surfaces and export buffer for a size-square grid over the four corners, then clears it.
LevelWater3C* World_StepState_helper_82389160(LevelWater3C* surface, GameWorld* world, LevelWater* water,
                                              const Vec4* corners, int32_t size); // 0x82389160
// Clears scratchTexture to zero and the state and normals to (0.5, 0.5, 0, 0), then restarts at the player.
void World_util_8238A148(LevelWater3C* surface, D3DDevice* device); // 0x8238A148
// Steps the sim under the player and builds its normal map, unless online or the player has been out too long.
void DataRef_helper_8238A618(LevelWater3C* surface, D3DDevice* device, float time, float radius, LevelWater* water,
                             const RendererPlayer* player); // 0x8238A618

// The sim's passes, each a full-size draw resolved into one of its textures.
void Render_DrawFullscreenAndResolve(const LevelWater3C* surface, D3DDevice* device, D3DTexture* source,
                                     D3DTexture* destination); // 0x8238A0C8
void DataRef_helper_8238A3B0(const LevelWater3C* surface, D3DDevice* device, D3DSurface** targets,
                             D3DSurface** depth); // 0x8238A3B0
void Render_RestoreSavedRenderTargets(D3DDevice* device, D3DSurface* const* targets, D3DSurface* depth); // 0x8238A568
void DataRef_helper_823896F8(LevelWater3C* surface, D3DDevice* device, const Vec4* player, const Vec4* alongX,
                             const Vec4* alongZ, int32_t dx, int32_t dz, float push, float unk, float unk2,
                             int32_t inWater); // 0x823896F8
void DataRef_helper_82389340(LevelWater3C* surface, D3DDevice* device); // 0x82389340
void DataRef_helper_82389540(LevelWater3C* surface, D3DDevice* device); // 0x82389540
void DataRef_helper_82389BE8(LevelWater3C* surface, D3DDevice* device, int32_t interior, int32_t component,
                             int32_t dx, int32_t dz, int32_t passes, float rate, float time); // 0x82389BE8
void DataRef_helper_82389F60(LevelWater3C* surface, D3DDevice* device, int32_t interior, float time); // 0x82389F60
void DataRef_helper_823899F8(LevelWater3C* surface, D3DDevice* device, int32_t interior, int32_t dx, int32_t dz,
                             int32_t passes, float rate, float time); // 0x823899F8
void DataRef_helper_82389E10(LevelWater3C* surface, D3DDevice* device, int32_t interior, float time); // 0x82389E10
