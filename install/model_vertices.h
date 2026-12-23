#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "install/model_image.h"
#include "install/shader_code.h"

namespace install
{
struct VertexBuffer
{
    uint32_t at; // in the image
    uint32_t size;
    uint32_t stride = 0; // 0 when nothing draws it
    std::map<uint32_t, ShaderFormat> formats; // what a vertex has at each offset, without gaps
};

// What a model's vertex buffers hold, by the place of their header. A model has no declarations, but its draws name the
// buffers of each stream and the shader, whose fetches say the rest; false for a buffer they don't fully explain.
bool ReadVertexBuffers(const ModelImage& image, std::map<uint32_t, VertexBuffer>* out, std::string* why);

uint32_t VertexFormatBytes(ShaderFormat format); // 0 for one no model has

// A buffer's data in the order of assets/d3d_buffer.h.
std::vector<uint8_t> VerticesForPc(const ModelImage& image, const VertexBuffer& buffer);
} // namespace install
