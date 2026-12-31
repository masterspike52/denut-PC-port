#pragma once

#include <cstdint>

#include "core/math.h"

struct LightProbes;
struct WorldEnvironment;

// The ambient light at the transform's position, sixteen words a colour, with the light entries' too while lights is
// set; the index picks which of the probes' three scales it takes.
void LightProbes_GetLighting(LightProbes* probes, const Matrix44* transform, float* red, float* green,
                           float* blue, int32_t lights, int32_t scaleIndex); // 0x82218E98
void LightProbes_BlendAtPosition(LightProbes* probes, const Vec4* position, float* red, float* green, float* blue,
                           int32_t scaleIndex); // 0x82218F80
void LightProbe_Unpack(Vec4* out, const int16_t* packed); // 0x8238F7B8
void WorldEnvironment_AddLightAtTransform(WorldEnvironment* environment, uint32_t handle, const Matrix44* transform, float* red,
                                  float* green, float* blue); // 0x82377A48
