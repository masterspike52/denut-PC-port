#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "install/source_file.h"

namespace install
{
// A file made from an asset, content/<type>/<name><extension>.
struct Output
{
    std::string extension;
    std::vector<uint8_t> bytes;
};

struct Converter
{
    std::string_view type; // the game's name for the asset type
    uint32_t version;      // raise it when the output changes: the installer converts the type again
    // Adds the asset's files; the first is the one index.csv names, the rest are its companions.
    bool (*convert)(const SourceAsset& asset, std::vector<Output>* out, std::string* why);
};

// The types installed as JSON records (assets/record_types.h) have one too; null when nothing converts the type yet.
const Converter* FindConverter(std::string_view type);
// Changes whenever a converter is added or its version is raised.
uint32_t ConverterFingerprint();

std::vector<uint8_t> TextBytes(std::string_view text);
} // namespace install
