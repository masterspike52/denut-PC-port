#pragma once

#include <cstdint>
#include <span>
#include <vector>

struct D3DTexture;

// A texture of a PNG, JPEG or BMP file, or null when it isn't one. Its texels stay in the list, which has to outlive it.
D3DTexture* PictureTexture_Make(std::span<const uint8_t> file, std::vector<uint8_t>* texels);
// A white one, for plain rectangles.
D3DTexture* PictureTexture_MakePlain(std::vector<uint8_t>* texels);
