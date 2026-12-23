#pragma once

#include <string_view>

struct D3DPixelShader;
struct D3DVertexShader;

// The port's own shaders as the game's device has them, by the names in render/shader_library.h. Null when it can't.
namespace render
{
D3DVertexShader* MakeVertexShader(std::string_view name);
D3DPixelShader* MakePixelShader(std::string_view name);
} // namespace render
