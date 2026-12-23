#include "assets/loader.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <fstream>

#include "assets/record_types.h"
#include "platform/low_heap.h"

namespace assets
{
namespace
{
constexpr size_t kRecordAlignment = 16;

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

bool LoadRecord(const InstalledFile& file, LoadedAsset* out)
{
    RecordBlob blob;
    if (!ReadRecord(file, &blob, &out->size))
        return false;
    out->address = PlaceRecord(blob, kRecordAlignment);
    return out->address != nullptr;
}

constexpr Loader kLoaders[] = {
    {"bundle", LoadBundle},
    {"ddstexture", LoadDdsTexture},
    {"font", LoadFont},
    {"havok", LoadHavok},
    {"loctext", LoadLocText},
    {"model", LoadModel},
    {"pixelshader", LoadShader},
    {"streambundle", LoadStreamBundle},
    {"texture", LoadTexture},
    {"vertexshader", LoadShader},
};
constexpr Loader kRecordLoader = {"", LoadRecord};
} // namespace

bool InstalledFile::Read(std::vector<uint8_t>* out) const
{
    return ReadWhole(folder / row.file, out);
}

bool InstalledFile::ReadCompanion(std::string_view extension, std::vector<uint8_t>* out) const
{
    return ReadWhole(folder / CompanionFile(row, extension), out);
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

void* PlaceRecord(const RecordBlob& blob, size_t alignment)
{
    auto* const block = static_cast<uint8_t*>(platform::low_heap::Alloc(std::max<size_t>(blob.bytes.size(), 1), alignment));
    if (!block)
        return nullptr;
    std::memcpy(block, blob.bytes.data(), blob.bytes.size());
    for (const uint32_t slot : blob.pointers)
    {
        uint32_t value;
        std::memcpy(&value, block + slot, sizeof(value));
        value += static_cast<uint32_t>(reinterpret_cast<uintptr_t>(block));
        std::memcpy(block + slot, &value, sizeof(value));
    }
    return block;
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
