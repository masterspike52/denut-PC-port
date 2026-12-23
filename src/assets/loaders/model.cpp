#include <algorithm>
#include <cstddef>
#include <cstring>
#include <format>
#include <span>
#include <string>
#include <vector>

#include "assets/gpu_data.h"
#include "assets/loader.h"
#include "assets/shader_reference.h"
#include "assets/textures.h"
#include "assets/types/model_record.h"
#include "assets/types/shader_record.h"
#include "render/material.h"
#include "render/model_vertex.h"
#include "render/shader_library.h"

namespace assets
{
namespace
{
uint32_t WordAt(std::span<const uint8_t> bytes, size_t at)
{
    uint32_t value = 0;
    if (at <= bytes.size() && sizeof(value) <= bytes.size() - at)
        std::memcpy(&value, bytes.data() + at, sizeof(value));
    return value;
}

bool ReadUnsigned(const Json& item, std::string_view name, uint32_t* out)
{
    const Json* const value = item.Find(name);
    uint64_t number = 0;
    if (!value || !value->GetUnsigned(&number) || number > UINT32_MAX)
        return false;
    *out = static_cast<uint32_t>(number);
    return true;
}

// Writes bytes into the record, which must have room for them there.
bool Put(std::span<const uint8_t> bytes, size_t at, RecordBlob* blob)
{
    if (at > blob->bytes.size() || bytes.size() > blob->bytes.size() - at)
        return false;
    std::copy(bytes.begin(), bytes.end(), blob->bytes.begin() + static_cast<ptrdiff_t>(at));
    return true;
}

// The .glb's buffer views; the JSON says what the first ones are, and the others are only for viewers.
class ViewFile
{
public:
    bool Read(const InstalledFile& installed)
    {
        constexpr uint32_t kMagic = 0x46546C67; // "glTF"
        constexpr uint32_t kChunkJson = 0x4E4F534A;
        constexpr size_t kTextAt = 20; // after the file's header and its first chunk's
        constexpr size_t kChunkHeaderBytes = 8;
        if (!installed.Read(&file) || WordAt(file, 0) != kMagic || WordAt(file, 16) != kChunkJson)
            return false;
        const size_t length = WordAt(file, 12);
        if (file.size() < kTextAt + kChunkHeaderBytes || length > file.size() - kTextAt - kChunkHeaderBytes)
            return false;
        std::string why;
        if (!Json::Parse({reinterpret_cast<const char*>(file.data()) + kTextAt, length}, &document, &why))
            return false;
        binary = std::span<const uint8_t>(file).subspan(kTextAt + length + kChunkHeaderBytes);
        views = document.Find("bufferViews");
        return true;
    }

    // The view that an item of the JSON names.
    bool View(const Json& item, std::span<const uint8_t>* out) const
    {
        uint32_t index = 0;
        uint32_t at = 0;
        uint32_t bytes = 0;
        if (!ReadUnsigned(item, "view", &index) || !views || views->GetKind() != Json::Kind::Array ||
            index >= views->Count() || !ReadUnsigned(views->At(index), "byteOffset", &at) ||
            !ReadUnsigned(views->At(index), "byteLength", &bytes) || at > binary.size() || bytes > binary.size() - at)
            return false;
        *out = binary.subspan(at, bytes);
        return true;
    }

private:
    std::vector<uint8_t> file;
    Json document;
    std::span<const uint8_t> binary;
    const Json* views = nullptr;
};

bool AddBuffers(const Json& list, const ViewFile& views, RecordBlob* blob)
{
    for (size_t i = 0; i < list.Count(); ++i)
    {
        uint32_t at = 0;
        std::span<const uint8_t> bytes;
        const Json* const place = list.At(i).Find("at");
        if (!place || !ReadAid(*place, &at) || !views.View(list.At(i), &bytes) || !Put(bytes, at, blob))
            return false;
    }
    return true;
}

// Its header goes to each of its objects and its literals to where the graphs' lists point, as LoadShader has them.
// Which shader of ours it is comes after everything else, with what that draws with.
bool AddShader(const Json& item, const ViewFile& views, RecordBlob* blob)
{
    const Json* const objects = item.Find("objects");
    const Json* const place = item.Find("at");
    const Json* const data = item.Find("data");
    const Json* const code = data ? data->Find("program") : nullptr;
    const Json* const name = item.Find("shader");
    uint32_t at = 0;
    uint32_t headerBytes = 0;
    uint32_t codeOffset = 0;
    if (!objects || objects->GetKind() != Json::Kind::Array || !place || !ReadAid(*place, &at) || !code || !name ||
        name->GetKind() != Json::Kind::String || !ReadUnsigned(*data, "headerSize", &headerBytes) ||
        !ReadUnsigned(*code, "codeOffset", &codeOffset) || headerBytes < sizeof(D3DShaderCode) ||
        headerBytes > blob->bytes.size() || codeOffset > blob->bytes.size())
        return false;
    const render::Program* program = render::FindProgram(name->Text());
    std::span<const uint8_t> drawnWith;
    if (!program || (item.Find("view") && !views.View(item, &drawnWith)))
        return false;
    const size_t expected = program->stage == render::Stage::Vertex ? sizeof(render::ModelVertexData)
                                                                    : sizeof(render::MaterialData);
    if (!drawnWith.empty() && drawnWith.size() != expected)
        return false;
    if (!drawnWith.empty() && program->stage == render::Stage::Pixel)
    {
        render::MaterialData material;
        std::memcpy(&material, drawnWith.data(), sizeof(material));
        program = render::FindMaterialProgram(material);
    }

    RecordBlob shader;
    Codec codec(*data, headerBytes + codeOffset, &shader);
    VisitShaderRecord(codec, 0);
    if (!codec.Ok())
        return false;
    constexpr uint32_t kSlot = offsetof(D3DShaderCode, shaderAddress);
    const uint32_t reference = AddShaderReference(*program, drawnWith, blob);
    std::memcpy(shader.bytes.data() + kSlot, &reference, sizeof(reference));
    const std::span<const uint8_t> bytes(shader.bytes);
    for (size_t i = 0; i < objects->Count(); ++i)
    {
        uint32_t object = 0;
        if (!ReadAid(objects->At(i), &object) || !Put(bytes.first(headerBytes), object, blob))
            return false;
        blob->pointers.push_back(object + kSlot);
    }
    return Put(bytes.subspan(headerBytes), at, blob);
}

// The n-th TextureAsset among the objects has the files named .<n>.
bool AddModelTextures(const InstalledFile& file, const Json& objects, RecordBlob* blob)
{
    uint32_t index = 0;
    for (size_t i = 0; i < objects.Count(); ++i)
    {
        uint32_t at = 0;
        if (objects.At(i).Find("type")->Text() != "TextureAsset")
            continue;
        if (!ReadAid(*objects.At(i).Find("at"), &at) || !AddTextures(file, std::format(".{}", index++), at, blob))
            return false;
    }
    return true;
}
} // namespace

// The chunk table and its chunks, the vertex and index buffers, the shaders, then the textures the model holds itself.
bool LoadModel(const InstalledFile& file, LoadedAsset* out)
{
    std::vector<uint8_t> text;
    std::string why;
    Json document;
    ViewFile views;
    if (!file.ReadCompanion(".json", &text) ||
        !Json::Parse({reinterpret_cast<const char*>(text.data()), text.size()}, &document, &why) || !views.Read(file))
        return false;
    const Json* const data = document.Find("data");
    const Json* const buffers = document.Find("buffers");
    const Json* const shaders = document.Find("shaders");
    uint32_t bytes = 0;
    if (!data || !buffers || buffers->GetKind() != Json::Kind::Array || !shaders ||
        shaders->GetKind() != Json::Kind::Array || !ReadUnsigned(document, "size", &out->size) ||
        !ReadUnsigned(document, "gpuSize", &out->gpuSize) || !ReadUnsigned(document, "recordSize", &bytes) || !bytes)
        return false;

    RecordBlob blob;
    ModelCodec codec(*data, ModelKinds(), bytes, &blob);
    codec.VisitObjects("objects", kModelFirstKind);
    if (!codec.Ok() || !AddBuffers(*buffers, views, &blob))
        return false;
    for (size_t i = 0; i < shaders->Count(); ++i)
    {
        if (!AddShader(shaders->At(i), views, &blob))
            return false;
    }
    if (!AddModelTextures(file, *data->Find("objects"), &blob))
        return false;
    out->address = PlaceRecord(blob, kModelPartAlignment);
    return out->address != nullptr;
}
} // namespace assets
