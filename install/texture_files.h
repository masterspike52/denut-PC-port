#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "assets/codec.h"
#include "install/converter.h"

namespace install
{
// The bytes of an asset that a texture's pixels take.
struct TexturePixels
{
    uint32_t region = 0;
    uint32_t offset = 0;
    uint32_t size = 0;
};

// Adds the DDS files of the texture record (assets/types/texture_record.h) at a place in the asset, as
// assets::AddTextures wants them: <name>.dds, or <name>.<frame>.dds for each frame of an animated one.
bool ConvertTextureFiles(const assets::RecordSource& source, assets::RecordSource::Target record, std::string_view name,
                         std::vector<Output>* out, TexturePixels* pixels, std::string* why);
} // namespace install
