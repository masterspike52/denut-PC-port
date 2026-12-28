#pragma once

#include <Metal/Metal.hpp>

#include "render/backend.h"
#include "render/metal_shader.h"

// What the numbers of formats and states, which are Direct3D's, are for Metal.
namespace render::metal
{
MTL::PixelFormat PixelFormatOf(Format format); // invalid when none stands for it

// How a buffer has texels, in blocks of so many texels to a side. Of the depth format it's the depth alone.
struct BlockLayout
{
    uint32_t bytes;
    uint32_t side;
};
BlockLayout BlockLayoutOf(Format format);

// Not every Mac has the formats of 16 bits with several components, so their textures are B8G8R8A8.
bool IsWidened(Format format);
void WidenRow(Format format, const std::byte* from, std::byte* to, uint32_t count);

MTL::VertexFormat VertexFormatOf(Format format, InputType type); // invalid when a shader's type can't have it

MTL::PrimitiveType PrimitiveOf(uint8_t topology);
MTL::CompareFunction CompareOf(uint8_t func);
MTL::StencilOperation StencilOf(uint8_t op);
MTL::CullMode CullOf(uint8_t cull);
void SetBlend(MTL::RenderPipelineColorAttachmentDescriptor* target, const BlendTarget& blend);
void SetSampler(MTL::SamplerDescriptor* sampler, const SamplerState& state); // but for the bias, which not all can have
} // namespace render::metal
