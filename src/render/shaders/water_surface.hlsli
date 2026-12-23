#ifndef DENUT_WATER_SURFACE_HLSLI
#define DENUT_WATER_SURFACE_HLSLI

#include "vertex.hlsli"
#include "water_common.hlsli"

// The levels' water, as src/game/water_render.cpp sets it up: a sheet of quads around the eye and a grid of triangles.

static const uint kClipRow = 0;

static float greatestPull = c[234].y;   // the distance from which on the pull stays the same
static float4 sheetBounds = c[235];     // the least and greatest x, then z
static float4 sheetCorner = c[236];     // and 1 / the determinant of the sheet's two edges
static float3 sheetV = c[237].xyz;      // from the corner along v
static float3 sheetU = c[238].xyz;      // and along u
static float pullExponent = c[240].w;
static float pullStrength = c[241].w;
static float3 eye = c[254].xyz;

// The texture coordinates on the sheet.
float2 OnSheet(float3 position)
{
    const float2 from = position.xz - sheetCorner.xz;
    return float2(from.x * sheetV.z - from.y * sheetV.x, from.y * sheetU.x - from.x * sheetU.z) * sheetCorner.w;
}

// Moves a vertex of the sheet towards the eye, where more of them are needed. Those near the sheet's edges stay.
float3 PulledToEye(float3 position, float edgeWidth)
{
    const float4 fromEdges = abs(position.xxzz - sheetBounds);
    const bool isInside = min(min(fromEdges.x, fromEdges.y), min(fromEdges.z, fromEdges.w)) > edgeWidth;
    const float3 toEye = eye - position;
    const float away = max(max(abs(toEye.x), abs(toEye.z)), 1e-6);
    const float share = isInside ? min(away, greatestPull) / away : 0.0;
    position.xz += toEye.xz * pullStrength * Power(share, pullExponent);
    return position;
}

#endif
