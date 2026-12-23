#pragma once

#include <cstdint>
#include <string_view>

#include "assets/loader.h"

namespace assets
{
// Adds the pixels of the texture record at an offset of the blob and fills in its headers. Its DDS file is the
// asset's companion <name>.dds, or <name>.<frame>.dds for each frame of an animated one.
bool AddTextures(const InstalledFile& file, std::string_view name, uint32_t record, RecordBlob* blob);
} // namespace assets
