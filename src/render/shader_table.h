#pragma once

#include <cstdint>
#include <span>

#include "render/backend.h"

// What cmake/shaders.cmake makes of the .list files in src/render/shaders, in shader_table.cpp of the build folder.
namespace render
{
struct CompiledShader
{
    const char* name;
    Stage stage;
    uint16_t resource; // of the exe, with its bytecode; the one after it has a pixel shader's with the alpha test
    uint16_t firstAsset;
    uint16_t assetCount;
};
constexpr uint16_t kVulkanResources = 10000; // from a shader's resource to the one with its SPIR-V

std::span<const CompiledShader> CompiledShaders();
std::span<const uint32_t> CompiledShaderAssets();
} // namespace render
