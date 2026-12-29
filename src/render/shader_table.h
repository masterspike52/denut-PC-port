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
    bool isForRays; // only Direct3D 12 has it, and nothing knows what it reads
};
constexpr uint16_t kCodeResources = 10000; // from a shader's resource to the one with the next kind of ShaderCode
constexpr uint16_t kMaterialMetalShadersResource = 997; // like those in material.h

std::span<const CompiledShader> CompiledShaders();
std::span<const uint32_t> CompiledShaderAssets();
} // namespace render
