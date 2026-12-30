#include "game/picture_texture.h"

#include "assets/d3d_texture.h"
#include "assets/revision.h"
#include "core/memory.h"
#include "render/d3dx_image.h"

namespace
{
constexpr uint32_t kTexelBytes = 4;

// The menus name a texture by its address in 32 bits, so its header lies in the game's own memory.
D3DTexture* MakeTexture(const std::vector<uint8_t>& texels, uint32_t width, uint32_t height)
{
    auto* const texture = static_cast<D3DTexture*>(Mem_AllocZeroed(sizeof(D3DTexture)));
    if (!texture)
        return nullptr;
    texture->format = kDxgiB8G8R8A8Unorm;
    texture->width = static_cast<uint16_t>(width);
    texture->height = static_cast<uint16_t>(height);
    texture->depth = 1;
    texture->kind = D3DTexture::Kind::Flat;
    texture->levels = 1;
    for (uint8_t i = 0; i < kTexelBytes; ++i)
        texture->components[i] = i;
    texture->size = static_cast<uint32_t>(texels.size());
    texture->data = texels.data();
    texture->revision = NextRevision();
    return texture;
}
} // namespace

D3DTexture* PictureTexture_Make(std::span<const uint8_t> file, std::vector<uint8_t>* texels)
{
    constexpr uint32_t kLargest = 8192;
    render::ImageFileInfo info{};
    if (file.empty() || !render::ReadImageFile(file.data(), static_cast<uint32_t>(file.size()), &info, texels) ||
        info.width > kLargest || info.height > kLargest)
        return nullptr;
    return MakeTexture(*texels, info.width, info.height);
}

D3DTexture* PictureTexture_MakePlain(std::vector<uint8_t>* texels)
{
    constexpr uint32_t kSide = 4;
    texels->assign(size_t{kSide} * kSide * kTexelBytes, 0xFF);
    return MakeTexture(*texels, kSide, kSide);
}
