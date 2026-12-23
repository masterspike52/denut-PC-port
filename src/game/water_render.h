#pragma once

#include <cstdint>

#include "core/math.h"

struct D3DDevice;
struct LevelWater;
struct LevelWaterBody;
struct LevelWater3C;

// Copies the scene for the water, then draws each body with the view and the projection (the viewport's when null).
void Game_RenderFrame_helper_8223B818(LevelWater* water, int32_t viewport, const Matrix44* projection); // 0x8223B818
// Draws a water body: its prepasses export the grid and sheet surfaces, then each is drawn twice under predication.
void Game_RenderFrame_helper_82386BF8(LevelWaterBody* body, D3DDevice* device, const Matrix44* view,
                                      const Matrix44* projection, int32_t viewport); // 0x82386BF8
// Pixel and vertex constant 255: (simU, simU + simShare, simV, simV + simShare).
void Game_RenderFrame_helper_821C33B8(const LevelWater3C* source, D3DDevice* device); // 0x821C33B8
// The ripple animation's place in its current frame, 0 to 1.
float Game_RenderFrame_helper_82388DC8(const LevelWaterBody* body); // 0x82388DC8
// Steps the body's two layer heights and its current by the time.
void DataRef_helper_82386B10(LevelWaterBody* body, float time); // 0x82386B10
