#pragma once

#include "physics/jolt.h"

namespace physics
{
constexpr float kDegenerateArea = 1e-7f; // flt_82D77574

// hkpTriangleUtil::isDegenerate, 0x82937FE8, less its test of the edges' products. No mesh gets such a triangle.
inline bool IsDegenerate(const JPH::Vec3* v)
{
    return (v[0] - v[1]).Cross(v[0] - v[2]).LengthSq() < kDegenerateArea;
}

// Jolt's mesh for the triangles; null when it can't make one. It takes long for a level's, so that comes from
// KeepMesh (built_mesh.h) if it was given the same triangles'.
JPH::RefConst<JPH::Shape> MeshFor(const JPH::TriangleList& faces);
} // namespace physics
