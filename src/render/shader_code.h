#pragma once

#include <cstdint>
#include <span>

// The code of shaders has the same address for good. But the thousands of the materials' are only read once or twice
// each, so theirs stays packed the rest of the time.
namespace render
{
// Has to be there while something reads the code of a shader, or the start of it. Any thread can make one.
class ShaderCodeUse
{
public:
    explicit ShaderCodeUse(std::span<const uint8_t> code);
    ShaderCodeUse(const ShaderCodeUse&) = delete;
    ShaderCodeUse& operator=(const ShaderCodeUse&) = delete;
    ~ShaderCodeUse();

private:
    std::span<const uint8_t> m_code;
};

void DropUnusedShaderCode(); // what hasn't been used for a while, call it now and again
} // namespace render
