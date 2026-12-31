#pragma once

#include <cstdint>

#include "core/math.h"

struct D3DDevice;
struct LevelWater;
struct LevelWaterBody;
struct LevelWaterSurfaceSim;

// Copies the scene for the water, then draws each body with the view and the projection (the viewport's when null).
void LevelWater_Render(LevelWater* water, int32_t viewport, const Matrix44* projection); // 0x8223B818
// Draws a water body: its prepasses export the grid and sheet surfaces, then each is drawn twice under predication.
void LevelWaterBody_Render(LevelWaterBody* body, D3DDevice* device, const Matrix44* view,
                                      const Matrix44* projection, int32_t viewport); // 0x82386BF8
// Pixel and vertex constant 255: (simU, simU + simShare, simV, simV + simShare).
void LevelWaterSurfaceSim_SetAreaConstants(const LevelWaterSurfaceSim* source, D3DDevice* device); // 0x821C33B8
// How far through all its frames the ripple animation is, 0 to 1.
float LevelWaterBody_GetRippleCycleShare(const LevelWaterBody* body); // 0x82388DC8
// Steps the body's two layer heights and its current by the time.
void LevelWaterBody_StepLevelsAndCurrent(LevelWaterBody* body, float time); // 0x82386B10
