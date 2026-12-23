#pragma once

#include <cstddef>
#include <cstdint>

// Turns the formats of assets/d3d_texture.h into texels of four bytes, blue first, and back. The texels are what a
// shader reads, so a grey format has its value in all three colours.
namespace render
{
constexpr uint32_t kTexelBytes = 4;

// One slice, whose rows of blocks are rowPitch apart; the texels' rows have no gaps. False for an unknown format.
bool DecodeTexels(uint32_t format, const uint8_t* rows, size_t rowPitch, uint32_t width, uint32_t height,
                  uint8_t* texels);
bool EncodeTexels(uint32_t format, const uint8_t* texels, uint32_t width, uint32_t height, uint8_t* rows,
                  size_t rowPitch);
} // namespace render
