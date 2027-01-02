#pragma once

#include <cstdint>

struct D3DIndexBuffer;
struct D3DVertexBuffer;

namespace render
{
// Where a model's triangles are altogether, for the rays that are aimed at those that shine.
struct GlowShape
{
    float middle[3] = {};
    float radius = 0.0f;
    float area = 0.0f; // 0 when nothing is known of it
};

// Of the first so many indices, before anything moves the vertices. copies is how many of each vertex the indices mean.
GlowShape GlowShape_Of(const D3DVertexBuffer& vertices, uint32_t stride, bool isWholeFloats,
                       const D3DIndexBuffer& indices, uint32_t indexCount, uint32_t copies);
} // namespace render
