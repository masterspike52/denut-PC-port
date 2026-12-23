#include <algorithm>
#include <format>

#include "assets/types/shader_record.h"
#include "core/asset_id.h"
#include "install/big_endian.h"
#include "install/converters/converters.h"

namespace install
{
namespace
{
constexpr uint32_t kInstructionBytes = 12;

// The asset up to its microcode.
class ShaderHeader : public assets::RecordSource
{
public:
    explicit ShaderHeader(std::span<const uint8_t> data_) : data(data_) {}

    std::span<const uint8_t> Region(uint32_t region) const override
    {
        return region ? std::span<const uint8_t>() : data;
    }
    bool Pointer(uint32_t, uint32_t, Target*) const override { return false; }

private:
    std::span<const uint8_t> data;
};

} // namespace

// The .json has what's around the microcode. What stands for that is in the game: src/render/shaders lists it by its id.
bool ConvertShader(const SourceAsset& asset, std::vector<Output>* out, std::string* why)
{
    const auto data = asset.Part(".data");
    *why = "a damaged shader";
    if (data.size() < assets::kShaderHeaderBytes)
        return false;
    const uint64_t headerBytes = BigU32(&data[0x04]);
    const uint64_t end = headerBytes + BigU32(&data[0x08]);
    const uint64_t programAt = BigU32(&data[0x18]);
    if (end > data.size() || programAt + sizeof(uint32_t) > headerBytes)
        return false;
    const uint64_t codeAt = headerBytes + BigU32(&data[programAt]);
    if (codeAt > end || (end - codeAt) % kInstructionBytes)
        return false;
    if (std::any_of(data.begin() + static_cast<ptrdiff_t>(end), data.end(), [](uint8_t byte) { return byte != 0; }))
    {
        *why = "a shader with something after its microcode";
        return false;
    }
    const uint32_t type = AssetId_GetType(asset.Id());
    if ((type == AssetType_VertexShader) != ((BigU32(&data[0]) & assets::kShaderIsVertex) != 0))
    {
        *why = "a shader of the other kind";
        return false;
    }

    const ShaderHeader header(data.first(codeAt));
    assets::Json record;
    assets::Codec codec(header, &record);
    assets::VisitShaderRecord(codec, 0);
    codec.CheckCoverage();
    if (!codec.Ok())
    {
        *why = codec.Problem();
        return false;
    }

    assets::Json document = assets::Json::Object();
    document.Set("asset", assets::Json::String(std::format("0x{:08x}", asset.Id())));
    document.Set("type", assets::Json::String(AssetType_Get(type)->name));
    document.Set("size", assets::Json::Unsigned(data.size()));
    document.Set("data", std::move(record));
    out->push_back({".json", TextBytes(document.Dump())});
    return true;
}
} // namespace install
