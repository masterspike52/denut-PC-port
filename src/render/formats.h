#pragma once

#include <cstdint>

// What the Xbox's D3DFORMATs are here. The low 6 bits are the GPU's texture format and bits 18 to 29 the swizzle.
namespace render
{
struct FormatInfo
{
    uint32_t dxgi;          // a DXGI_FORMAT; depth formats are the R32_FLOAT that shaders read
    uint32_t bytesPerBlock; // the Xbox's, which the game's memory has too
    uint32_t blockWidth;
    uint32_t blockHeight;
    bool swizzled; // the DXGI format's red and blue are the Xbox's third and first components
};

// False for a format that no DXGI_FORMAT stands for.
bool GetFormatInfo(uint32_t d3dFormat, FormatInfo* info);

bool IsDepthFormat(uint32_t d3dFormat);
bool IsFloatDepthFormat(uint32_t d3dFormat); // 24 bits of 20e4 floating point instead of a fraction

// The DXGI_FORMAT of a surface to draw to, 0 for none. Formats the PC can't draw to get a wider one.
uint32_t TargetFormat(uint32_t d3dFormat);

// What the fetch's four components read, in three bits each: 0 to 3 are the texture's own, 4 is zero and 5 one. All of
// it is 0 for the texture's own in their order.
uint32_t TextureComponents(uint32_t d3dFormat);
uint32_t PackComponents(uint32_t x, uint32_t y, uint32_t z, uint32_t w);
uint32_t UnpackComponent(uint32_t packed, uint32_t place);

// The DXGI_FORMAT of a vertex element, 0 for none. Signed components of 10 and 11 bits come as whole numbers, which the
// shaders that have them unpack.
uint32_t VertexFormat(uint32_t declType);
} // namespace render
