#pragma once

#include <cstdint>

#include "core/math.h"

struct D3DTexture;
struct LevelWaterHit;
struct GameWorld;

extern float g_fogTriangle[3][4]; // the fog's screen triangle: x, y, u, v; its UVs are set to the viewport each draw

// g_environmentConstants's ranges as projected depth: waterFogValues[0] to [1] scaled by [3] in x and y,
// desaturateStart to desaturateEnd in z and w.
Vec4 FxFog_GetWaterFogFactors(); // 0x8231DC90
// A quarter-scale rotation by half the angle as a 2x2 matrix, its offset about (0.5, 0.5), then two zeros.
void FxFog_GetRippleRotation(float angle, float* out); // 0x8231DDA8
int32_t World_GetWaterHeight(GameWorld* world, const float* point, float* height,
                                         LevelWaterHit* hit); // 0x823A0B98
// The world's fog over the viewport through its FxFog shaders, with the water effects near or under the surface;
// 0 without fog.
int32_t FxFog_Render(GameWorld* world, int32_t viewport, D3DTexture* texture,
                                         D3DTexture* texture2); // 0x821E6B70
