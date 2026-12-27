#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace render::vulkan
{
// What a compiled shader declares, a bit for each binding of its sets in vulkan_bindings.h.
struct ShaderInterface
{
    struct Input
    {
        std::string semantic;
        uint32_t index;
        uint32_t location;
    };

    uint64_t bindings[4] = {}; // by set
    std::vector<Input> inputs; // a vertex shader's, by the names that the compiler has given them
    uint32_t outputs = 0;      // a bit for each location, which are the targets for a pixel shader
};

ShaderInterface ReadShaderInterface(std::span<const uint8_t> code);
const char* EntryPointOf(std::span<const uint8_t> code); // its name, in the code itself

// Whether a pixel shader leaves pixels out or sets their depth or samples, so that it counts without a colour too.
bool DoesMoreThanColor(std::span<const uint8_t> code);
} // namespace render::vulkan
