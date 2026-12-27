#pragma once

#include <cstdint>
#include <span>

#include "assets/codec.h"

namespace assets
{
// Adds a render::ShaderReference with the shader's data after it, and gives its offset, for D3DShaderCode::shaderAddress.
// The slot says how to find its program.
uint32_t AddShaderReference(ShaderSlot slot, std::span<const uint8_t> data, RecordBlob* blob);
} // namespace assets
