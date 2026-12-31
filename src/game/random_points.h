#pragma once

#include <cstdint>

struct Vec4;

// Random points in shapes centred on the origin; with edge set they land on the shape's edge. All draw from
// g_randomSeed.
float Random_AngleInRange(float a, float b); // 0x82368428, a range with a > b wraps through pi
int32_t Random_IntInRangeSeeded(uint32_t* seed, int32_t low, int32_t high); // 0x82368500, from the given seed
float Random_FloatInRangeSeeded(uint32_t* seed, float low, float high);     // 0x82368578, from the given seed
bool Random_ChanceSeeded(uint32_t* seed, float chance);                     // 0x823685C0
void Random_PointInBox(Vec4* out, int32_t edge, const Vec4* size); // 0x82368610, sets x, y and z
void Random_PointInEllipseXZ(Vec4* out, int32_t edge, const float* size); // 0x82368780, a disc; size is x and z
void Random_PointInRectXZ(Vec4* out, int32_t edge, const float* size); // 0x82368848, sets x, y and z
void Random_PointInCylinderAlongX(Vec4* out, int32_t edge, const Vec4* size, float a, float b); // 0x82368970

// The same around a centre.
void Random_PointInDisc(Vec4* out, const Vec4* centre, float radius);       // 0x82369BF8
void Random_PointInSphere(Vec4* out, const Vec4* centre, float radius);     // 0x82369CB8
void Random_PointInHemisphere(Vec4* out, const Vec4* centre, float radius); // 0x82369DA8
