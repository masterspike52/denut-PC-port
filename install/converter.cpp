#include "install/converter.h"

#include <format>
#include <map>

#include "assets/record_types.h"
#include "core/asset_id.h"
#include "install/converters/converters.h"

namespace install
{
bool RecordDocument(const SourceAsset& asset, assets::Json* out, std::string* why)
{
    const std::string_view name = AssetType_Get(AssetId_GetType(asset.Id()))->name;
    assets::Json data;
    assets::Codec codec(asset, &data, asset.Id());
    assets::FindRecordType(name)->visit(codec, 0);
    codec.CheckCoverage();
    if (!codec.Ok())
    {
        *why = codec.Problem();
        return false;
    }

    assets::Json document = assets::Json::Object();
    document.Set("asset", assets::Json::String(std::format("0x{:08x}", asset.Id())));
    document.Set("type", assets::Json::String(name));
    document.Set("size", assets::Json::Unsigned(codec.Size()));
    document.Set("data", std::move(data));
    *out = std::move(document);
    return true;
}

namespace
{
bool ConvertRecord(const SourceAsset& asset, std::vector<Output>* out, std::string* why)
{
    assets::Json document;
    if (!RecordDocument(asset, &document, why))
        return false;
    out->push_back({".json", TextBytes(document.Dump())});
    return true;
}

constexpr Converter kConverters[] = {
    {"anim", 2, ConvertAnim},
    {"ddstexture", 1, ConvertDdsTexture},
    {"font", 3, ConvertFont},
    {"havok", 2, ConvertHavok},
    {"loctext", 1, ConvertLocText},
    {"model", 4, ConvertModel},
    {"pixelshader", 4, ConvertShader},
    {"texture", 2, ConvertTextureAsset},
    {"vertexshader", 4, ConvertShader},
    {"xmv", 1, ConvertXmv},
    {"xwavebank", 1, ConvertXWaveBank},
};

const std::map<std::string_view, Converter>& Converters()
{
    static const std::map<std::string_view, Converter> converters = [] {
        std::map<std::string_view, Converter> all;
        for (const assets::RecordType& type : assets::RecordTypes())
            all[type.name] = {type.name, type.version, ConvertRecord};
        for (const Converter& converter : kConverters) // one of a type's own comes before the record's
            all[converter.type] = converter;
        return all;
    }();
    return converters;
}
} // namespace

const Converter* FindConverter(std::string_view type)
{
    const auto it = Converters().find(type);
    return it == Converters().end() ? nullptr : &it->second;
}

uint32_t ConverterFingerprint()
{
    uint32_t hash = 0x811C9DC5; // FNV-1a
    const auto add = [&](std::string_view text) {
        for (const char c : text)
            hash = (hash ^ static_cast<uint8_t>(c)) * 0x01000193;
    };
    for (const auto& [name, converter] : Converters())
        add(std::format("{} {}\n", name, converter.version));
    return hash;
}

std::vector<uint8_t> TextBytes(std::string_view text)
{
    return {text.begin(), text.end()};
}
} // namespace install
