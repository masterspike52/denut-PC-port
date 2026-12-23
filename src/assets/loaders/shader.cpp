#include <cstddef>
#include <cstring>

#include "assets/gpu_data.h"
#include "assets/loader.h"
#include "assets/shader_reference.h"
#include "assets/types/shader_record.h"
#include "render/shader_library.h"

namespace assets
{
namespace
{
constexpr size_t kAlignment = alignof(render::ShaderReference);
}

uint32_t AddShaderReference(const render::Program& program, std::span<const uint8_t> data, RecordBlob* blob)
{
    const render::ShaderReference reference{&program, static_cast<uint32_t>(data.size())};
    const size_t at = (blob->bytes.size() + kAlignment - 1) & ~(kAlignment - 1);
    blob->bytes.resize(at + sizeof(reference));
    std::memcpy(blob->bytes.data() + at, &reference, sizeof(reference));
    blob->bytes.insert(blob->bytes.end(), data.begin(), data.end());
    return static_cast<uint32_t>(at);
}

// The Xbox's record in PC byte order, then which shader of ours it is. Where the microcode was stays zero, as nothing on
// PC reads it.
bool LoadShader(const InstalledFile& file, LoadedAsset* out)
{
    Json document;
    if (!file.ReadJson(&document))
        return false;
    const Json* const size = document.Find("size");
    const Json* const data = document.Find("data");
    uint64_t bytes = 0;
    if (!size || !data || !size->GetUnsigned(&bytes) || bytes < sizeof(D3DShaderCode) || bytes > UINT32_MAX)
        return false;

    RecordBlob blob;
    Codec codec(*data, static_cast<uint32_t>(bytes), &blob);
    VisitShaderRecord(codec, 0);
    if (!codec.Ok())
        return false;
    out->size = codec.Size();

    D3DShaderCode code;
    std::memcpy(&code, blob.bytes.data(), sizeof(code));
    const render::Program* const program = render::FindAssetProgram(file.Row().id, (code.flags & kShaderIsVertex) != 0);
    if (!program)
        return false;
    constexpr uint32_t kSlot = offsetof(D3DShaderCode, shaderAddress);
    const uint32_t reference = AddShaderReference(*program, {}, &blob);
    std::memcpy(blob.bytes.data() + kSlot, &reference, sizeof(reference));
    blob.pointers.push_back(kSlot);
    out->address = PlaceRecord(blob, kAlignment);
    return out->address != nullptr;
}
} // namespace assets
