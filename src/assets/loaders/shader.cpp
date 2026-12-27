#include <cstddef>
#include <cstring>
#include <utility>

#include "assets/gpu_data.h"
#include "assets/loader.h"
#include "assets/shader_reference.h"
#include "assets/types/shader_record.h"
#include "render/shader_library.h"

namespace assets
{
uint32_t AddShaderReference(ShaderSlot slot, std::span<const uint8_t> data, RecordBlob* blob)
{
    constexpr size_t kAlignment = alignof(render::ShaderReference);
    const render::ShaderReference reference{nullptr, static_cast<uint32_t>(data.size())};
    const size_t at = (blob->bytes.size() + kAlignment - 1) & ~(kAlignment - 1);
    blob->bytes.resize(at + sizeof(reference));
    std::memcpy(blob->bytes.data() + at, &reference, sizeof(reference));
    blob->bytes.insert(blob->bytes.end(), data.begin(), data.end());
    slot.at = static_cast<uint32_t>(at);
    blob->shaders.push_back(std::move(slot));
    return static_cast<uint32_t>(at);
}

// The Xbox's record in PC byte order, then which shader of ours it is. Where the microcode was stays zero, as nothing on
// PC reads it.
bool BuildShader(const InstalledFile& file, BuiltAsset* out)
{
    Json document;
    if (!file.ReadJson(&document))
        return false;
    const Json* const size = document.Find("size");
    const Json* const data = document.Find("data");
    uint64_t bytes = 0;
    if (!size || !data || !size->GetUnsigned(&bytes) || bytes < sizeof(D3DShaderCode) || bytes > UINT32_MAX)
        return false;

    RecordBlob& blob = out->blob;
    Codec codec(*data, static_cast<uint32_t>(bytes), &blob);
    VisitShaderRecord(codec, 0);
    if (!codec.Ok())
        return false;
    out->size = codec.Size();

    D3DShaderCode code;
    std::memcpy(&code, blob.bytes.data(), sizeof(code));
    ShaderSlot slot;
    slot.found = code.flags & kShaderIsVertex ? ShaderSlot::Found::ByVertexAsset : ShaderSlot::Found::ByPixelAsset;
    slot.asset = file.Row().id;
    constexpr uint32_t kSlot = offsetof(D3DShaderCode, shaderAddress);
    const uint32_t reference = AddShaderReference(std::move(slot), {}, &blob);
    std::memcpy(blob.bytes.data() + kSlot, &reference, sizeof(reference));
    blob.pointers.push_back(kSlot);
    return true;
}
} // namespace assets
