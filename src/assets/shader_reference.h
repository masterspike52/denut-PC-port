#pragma once

#include <cstdint>
#include <span>

#include "assets/codec.h"

namespace render
{
struct Program;
}

namespace assets
{
// Adds a render::ShaderReference with the shader's data after it, and gives its offset, for D3DShaderCode::shaderAddress.
uint32_t AddShaderReference(const render::Program& program, std::span<const uint8_t> data, RecordBlob* blob);
} // namespace assets
