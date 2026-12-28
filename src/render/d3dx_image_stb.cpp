#include "render/d3dx_image.h"

#include <stb_image.h>
#include <stb_image_write.h>

#include <cstring>
#include <memory>
#include <utility>

namespace render
{
namespace
{
constexpr uint32_t kTexelBytes = 4;
constexpr int kMaxEdge = 8192;
constexpr int kJpegQuality = 75; // libjpeg's default, which D3DX keeps

bool FileKind(const uint8_t* bytes, uint32_t size, ImageFile* file)
{
    constexpr uint8_t kJpeg[] = {0xFF, 0xD8, 0xFF};
    constexpr uint8_t kPng[] = {0x89, 'P', 'N', 'G'};
    constexpr uint8_t kBmp[] = {'B', 'M'};
    const auto begins = [&](const auto& with) { return size >= sizeof(with) && !std::memcmp(bytes, with, sizeof(with)); };
    if (begins(kJpeg))
        *file = ImageFile::Jpeg;
    else if (begins(kPng))
        *file = ImageFile::Png;
    else if (begins(kBmp))
        *file = ImageFile::Bmp;
    else
        return false;
    return true;
}

void Append(void* out, void* data, int size)
{
    const auto* const bytes = static_cast<const uint8_t*>(data);
    auto* const all = static_cast<std::vector<uint8_t>*>(out);
    all->insert(all->end(), bytes, bytes + size);
}
} // namespace

bool ReadImageFile(const void* data, uint32_t size, ImageFileInfo* info, std::vector<uint8_t>* texels)
{
    const auto* const bytes = static_cast<const uint8_t*>(data);
    const int count = static_cast<int>(size);
    int width = 0;
    int height = 0;
    int channels = 0;
    if (!FileKind(bytes, size, &info->file) || !stbi_info_from_memory(bytes, count, &width, &height, &channels) ||
        width <= 0 || height <= 0 || width > kMaxEdge || height > kMaxEdge)
        return false;
    info->width = static_cast<uint32_t>(width);
    info->height = static_cast<uint32_t>(height);
    if (!texels)
        return true;

    const std::unique_ptr<stbi_uc, void (*)(void*)> read(
        stbi_load_from_memory(bytes, count, &width, &height, &channels, kTexelBytes), stbi_image_free);
    if (!read)
        return false;
    texels->assign(read.get(), read.get() + size_t{info->width} * info->height * kTexelBytes);
    for (size_t i = 0; i < texels->size(); i += kTexelBytes)
        std::swap((*texels)[i], (*texels)[i + 2]);
    return true;
}

bool WriteImageFile(ImageFile file, const std::vector<uint8_t>& texels, uint32_t width, uint32_t height, bool alpha,
                    std::vector<uint8_t>* out)
{
    const bool jpeg = file == ImageFile::Jpeg;
    if (!jpeg && file != ImageFile::Png)
        return false;
    const size_t channels = alpha && !jpeg ? 4 : 3;
    std::vector<uint8_t> written;
    written.reserve(size_t{width} * height * channels);
    for (size_t i = 0; i + kTexelBytes <= texels.size(); i += kTexelBytes)
    {
        written.insert(written.end(), {texels[i + 2], texels[i + 1], texels[i]});
        if (channels == 4)
            written.push_back(texels[i + 3]);
    }
    out->clear();
    const int across = static_cast<int>(width);
    const int down = static_cast<int>(height);
    const int each = static_cast<int>(channels);
    return jpeg ? stbi_write_jpg_to_func(Append, out, across, down, each, written.data(), kJpegQuality) != 0
                : stbi_write_png_to_func(Append, out, across, down, each, written.data(), across * each) != 0;
}
} // namespace render
