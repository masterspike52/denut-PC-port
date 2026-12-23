#pragma once

#include <cstdint>

struct D3DDevice;

// What XUI's drawing and the font cache's clip by: render/shaders/interface_vertex.hlsl has four planes in clip space,
// from these constants on, of which one of zeros clips nothing.
namespace xui
{
constexpr uint32_t kClipPlaneConstants = 12;
constexpr uint32_t kClipPlanes = 4;

// Gives the vertex shader the device's planes, those that its clip mask has on.
void SetClipConstants(D3DDevice* device);
} // namespace xui
