#include "assets/loader.h"

#include <algorithm>
#include <charconv>
#include <fstream>

#include "assets/mods.h"
#include "assets/record_types.h"

namespace assets
{
namespace
{
bool ReadWhole(const std::filesystem::path& path, std::vector<uint8_t>* out)
{
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream)
        return false;
    out->resize(static_cast<size_t>(stream.tellg()));
    stream.seekg(0);
    stream.read(reinterpret_cast<char*>(out->data()), static_cast<std::streamsize>(out->size()));
    return stream.good() || out->empty();
}

bool BuildRecord(const InstalledFile& file, BuiltAsset* out)
{
    return ReadRecord(file, &out->blob, &out->size);
}

constexpr Loader kLoaders[] = {
    {"bundle", BuildBundle},
    {"ddstexture", BuildDdsTexture},
    {"font", BuildFont},
    {"havok", BuildHavok},
    {"loctext", BuildLocText},
    {"model", BuildModel},
    {"pixelshader", BuildShader},
    {"streambundle", BuildStreamBundle},
    {"texture", BuildTexture},
    {"vertexshader", BuildShader},
};
constexpr Loader kRecordLoader = {"", BuildRecord};
} // namespace

std::filesystem::path InstalledFile::PathOf(std::string_view file) const
{
    const std::filesystem::path* const changed = mods ? mods->Find(file) : nullptr;
    return changed ? *changed : folder / file;
}

bool InstalledFile::Read(std::vector<uint8_t>* out) const
{
    return ReadWhole(PathOf(row.file), out);
}

bool InstalledFile::ReadCompanion(std::string_view extension, std::vector<uint8_t>* out) const
{
    return ReadWhole(PathOf(CompanionFile(row, extension)), out);
}

bool InstalledFile::ReadJson(Json* out) const
{
    std::vector<uint8_t> text;
    std::string why;
    return Read(&text) && Json::Parse({reinterpret_cast<const char*>(text.data()), text.size()}, out, &why);
}

const Loader* FindLoader(std::string_view type)
{
    const auto it = std::find_if(std::begin(kLoaders), std::end(kLoaders),
                                 [type](const Loader& loader) { return loader.type == type; });
    if (it != std::end(kLoaders))
        return it;
    return FindRecordType(type) ? &kRecordLoader : nullptr;
}

bool ReadRecord(const InstalledFile& file, RecordBlob* blob, uint32_t* size)
{
    Json document;
    if (!file.ReadJson(&document))
        return false;
    const Json* const own = document.Find("size");
    const Json* const data = document.Find("data");
    uint64_t bytes = 0;
    if (!own || !data || !own->GetUnsigned(&bytes) || !bytes || bytes > UINT32_MAX)
        return false;

    Codec codec(*data, static_cast<uint32_t>(bytes), blob, file.Row().id);
    FindRecordType(file.Row().type)->visit(codec, 0);
    *size = codec.Size();
    return codec.Ok();
}

bool ReadAid(const Json& value, uint32_t* out)
{
    *out = 0;
    if (value.IsNull())
        return true;
    const std::string& text = value.Text();
    if (value.GetKind() != Json::Kind::String || !text.starts_with("0x"))
        return false;
    const char* const end = text.data() + text.size();
    const auto result = std::from_chars(text.data() + 2, end, *out, 16);
    return result.ec == std::errc() && result.ptr == end;
}
} // namespace assets
