#pragma once

#include <cstdint>
#include <span>

// The models' pixel shaders that no material describes, from src/render/shaders/models.list.
namespace install
{
struct SpecialModelShader
{
    uint64_t hash; // HashShaderCode's
    const char* name;
};

std::span<const SpecialModelShader> SpecialModelShaders(); // in model_shaders.cpp, which cmake/shaders.cmake makes
} // namespace install
