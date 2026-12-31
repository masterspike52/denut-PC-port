#pragma once

#include <cstdint>

#include "core/math.h"

struct D3DDevice;
struct D3DSurface;
struct D3DTexture;
struct LevelWater;
struct LevelWaterSurfaceSim;
struct GameWorld;
struct RendererPlayer;

// Makes the sim's textures, surfaces and export buffer for a size-square grid over the four corners, then clears it.
LevelWaterSurfaceSim* LevelWaterSurfaceSim_Init(LevelWaterSurfaceSim* surface, GameWorld* world, LevelWater* water,
                                              const Vec4* corners, int32_t size); // 0x82389160
// Clears scratchTexture to zero and the state and normals to (0.5, 0.5, 0, 0), then restarts at the player.
void LevelWaterSurfaceSim_Clear(LevelWaterSurfaceSim* surface, D3DDevice* device); // 0x8238A148
// Steps the sim under the player and builds its normal map, unless online or the player has been out too long.
void LevelWaterSurfaceSim_Step(LevelWaterSurfaceSim* surface, D3DDevice* device, float time, float radius, LevelWater* water,
                             const RendererPlayer* player); // 0x8238A618

// The sim's passes, each a full-size draw resolved into one of its textures.
void Render_DrawFullscreenAndResolve(const LevelWaterSurfaceSim* surface, D3DDevice* device, D3DTexture* source,
                                     D3DTexture* destination); // 0x8238A0C8
void LevelWaterSurfaceSim_BeginPasses(const LevelWaterSurfaceSim* surface, D3DDevice* device, D3DSurface** targets,
                             D3DSurface** depth); // 0x8238A3B0
void Render_RestoreSavedRenderTargets(D3DDevice* device, D3DSurface* const* targets, D3DSurface* depth); // 0x8238A568
void LevelWaterSurfaceSim_EvictAndAttenuate(LevelWaterSurfaceSim* surface, D3DDevice* device, const Vec4* player, const Vec4* alongX,
                             const Vec4* alongZ, int32_t dx, int32_t dz, float push, float evictionStrength, float unk2,
                             int32_t inWater); // 0x823896F8
void LevelWaterSurfaceSim_CorrectDensity(LevelWaterSurfaceSim* surface, D3DDevice* device); // 0x82389340
void LevelWaterSurfaceSim_ExportAverageDensity(LevelWaterSurfaceSim* surface, D3DDevice* device); // 0x82389540
void LevelWaterSurfaceSim_DiffuseVector(LevelWaterSurfaceSim* surface, D3DDevice* device, int32_t interior, int32_t component,
                             int32_t dx, int32_t dz, int32_t passes, float rate, float time); // 0x82389BE8
void LevelWaterSurfaceSim_AdvectVector(LevelWaterSurfaceSim* surface, D3DDevice* device, int32_t interior, float time); // 0x82389F60
void LevelWaterSurfaceSim_DiffuseScalar(LevelWaterSurfaceSim* surface, D3DDevice* device, int32_t interior, int32_t dx, int32_t dz,
                             int32_t passes, float rate, float time); // 0x823899F8
void LevelWaterSurfaceSim_AdvectScalar(LevelWaterSurfaceSim* surface, D3DDevice* device, int32_t interior, float time); // 0x82389E10
