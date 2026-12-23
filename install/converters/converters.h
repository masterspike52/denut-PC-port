#pragma once

#include <string>
#include <vector>

#include "install/converter.h"

namespace install
{
// A record type's JSON as the installer writes it, for a converter that adds companions to it. In converter.cpp.
bool RecordDocument(const SourceAsset& asset, assets::Json* out, std::string* why);

// Each in converters/<type>.cpp, with a row in converter.cpp.
bool ConvertAnim(const SourceAsset& asset, std::vector<Output>* out, std::string* why);
bool ConvertDdsTexture(const SourceAsset& asset, std::vector<Output>* out, std::string* why);
bool ConvertFont(const SourceAsset& asset, std::vector<Output>* out, std::string* why);
bool ConvertHavok(const SourceAsset& asset, std::vector<Output>* out, std::string* why);
bool ConvertLocText(const SourceAsset& asset, std::vector<Output>* out, std::string* why);
bool ConvertModel(const SourceAsset& asset, std::vector<Output>* out, std::string* why);
bool ConvertShader(const SourceAsset& asset, std::vector<Output>* out, std::string* why); // of either kind
bool ConvertTextureAsset(const SourceAsset& asset, std::vector<Output>* out, std::string* why);
bool ConvertXmv(const SourceAsset& asset, std::vector<Output>* out, std::string* why);
bool ConvertXWaveBank(const SourceAsset& asset, std::vector<Output>* out, std::string* why);
} // namespace install
