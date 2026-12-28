#pragma once

#include <cstdint>
#include <string_view>

#include "render/shader_bindings.h"

// What the names in the HLSL say, as shader_bindings.h describes them.
namespace render
{
uint32_t NumberOf(std::string_view digits);
bool FindUsage(std::string_view semantic, uint32_t* usage); // D3DDECLUSAGE
SamplerUse SamplerOf(std::string_view name, uint8_t slot);
TextureUse TextureOf(uint8_t slot, ViewKind view);
void AddRawView(std::string_view name, uint32_t slot, ShaderBindings* out);
MemoryUse MemoryOf(std::string_view name, uint32_t slot);
} // namespace render
