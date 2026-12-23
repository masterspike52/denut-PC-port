#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "install/model_image.h"
#include "install/model_vertices.h"

namespace install
{
// A buffer in a model's .gpu.
struct ModelBuffer
{
    enum class Kind
    {
        Vertices,
        Indices, // of 16 bits
        Water,   // a water grid's vertices, three floats each
    };

    uint32_t at; // in the image
    uint32_t size;
    Kind kind;
    const VertexBuffer* vertices; // what it holds, for Kind::Vertices
};

// Writes a model's .glb: a view for each of the buffers, then one for each other blob, all as the loader wants them,
// and the meshes, materials and skeleton for viewers. The codec must have visited the image before.
bool WriteModelGlb(const ModelImage& image, const std::map<uint32_t, VertexBuffer>& vertexBuffers,
                   std::span<const ModelBuffer> buffers, std::span<const std::vector<uint8_t>> views,
                   std::string_view name, std::vector<uint8_t>* out, std::string* why);
} // namespace install
