#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace install
{
// A texture as the Xbox's Direct3D describes it. tools/assets/check_texture.py has the same code in Python.
struct XboxTexture
{
    uint32_t format = 0; // a D3DFORMAT, with its tiling, byte order and swizzle
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t slices = 1; // an array's, or a cube's 6 faces
    bool cube = false;
    uint32_t levels = 1;
};

struct XboxTextureSize
{
    uint32_t base = 0; // level 0 of every slice, with whatever is packed in the same memory
    uint32_t mips = 0; // the levels that aren't in base; when both follow each other, base takes whole pages
};
constexpr uint32_t kXboxTexturePage = 4096;

bool MeasureTexture(const XboxTexture& texture, XboxTextureSize* out, std::string* why);
// Makes a DDS file of the texture's memory. Without base it starts at level 1, which has half the size.
bool ConvertTexture(const XboxTexture& texture, std::span<const uint8_t> base, std::span<const uint8_t> mips,
                    std::vector<uint8_t>* dds, std::string* why);
} // namespace install
