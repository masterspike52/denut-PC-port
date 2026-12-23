#pragma once

#include <cstdint>
#include <vector>

// JPEG, PNG and BMP files through the Windows Imaging Component. Apart from the rest of D3DX, as libraries/d3d.h and
// windows.h declare some of the same functions.
namespace render
{
enum class ImageFile : uint32_t // D3DXIMAGE_FILEFORMAT
{
    Bmp = 0,
    Jpeg = 1,
    Png = 3,
    Dds = 4, // not one of those here
};

struct ImageFileInfo
{
    ImageFile file;
    uint32_t width;
    uint32_t height;
};

// The texels are four bytes each, blue first, in rows without gaps. Data after the file's end is allowed.
bool ReadImageFile(const void* data, uint32_t size, ImageFileInfo* info, std::vector<uint8_t>* texels); // or null

// Without alpha the texels' fourth byte isn't read; a JPEG never has it.
bool WriteImageFile(ImageFile file, const std::vector<uint8_t>& texels, uint32_t width, uint32_t height, bool alpha,
                    std::vector<uint8_t>* out);
} // namespace render
