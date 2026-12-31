#pragma once

#include <cstdint>

#include "core/math.h"

struct Entity;
struct LevelWater;
struct LevelWaterSheet;
struct LevelWaterGridChunk;

// A model's chunk 24: one water sheet's four corners and the water entry it belongs to.
struct LevelWaterSheetChunk
{
    Vec4 corners[4];    // 0x00
    int32_t waterEntry; // 0x40, the water entry
};

// Counts skipsBodies down; at zero builds the current water's bodies from the world's background model, then clears it.
void LevelWater_BuildWhenDelayEnds(LevelWater* water); // 0x82385350
// Builds a body for each water entry the model's sheet (chunk 24) and grids (chunk 38) name, then the sim.
void LevelWater_BuildFromBackground(LevelWater* water, Entity* background); // 0x82385678
// Builds entry index's buffers and textures once, then adds a body for it with a sheet and/or a grid.
void LevelWater_BuildBody(LevelWater* water, int32_t index, const LevelWaterSheetChunk* sheet,
                                     const LevelWaterGridChunk* grids); // 0x82386720
// The sheet's 31 by 31 quads and its export buffer, and the grid's export buffer.
void LevelWaterSheet_CreateBuffers(LevelWaterSheet* entry, bool sheet, bool grid); // 0x82385818
// Gets the entry's textures and locks their data; the falloff only with a sheet.
void LevelWaterSheet_LoadTextures(LevelWaterSheet* entry, bool sheet); // 0x82386000
void LevelWaterSheet_ReadRippleTexels(LevelWaterSheet* entry); // 0x82385EC8, the ripple frames' bytes
void LevelWaterSheet_ReadSwellTexels(LevelWaterSheet* entry); // 0x82385DA0, the swell volume's bytes
void LevelWaterSheet_ReadHoleMaskTexels(LevelWaterSheet* entry); // 0x82385CA0, the hole mask's bytes
void LevelWaterSheet_LoadShaders(LevelWaterSheet* entry); // 0x82385B70, the shaders and their textures
void LevelWater_ReleaseSheets(LevelWater* water); // 0x82386450, frees what each built entry holds
// Frees the bodies, the entries' resources and the sim; the caller frees sheets, pendingLevels and the water.
void LevelWater_DestroyBodiesAndSim(LevelWater* water); // 0x82385568
