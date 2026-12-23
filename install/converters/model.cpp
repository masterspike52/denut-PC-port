#include <algorithm>
#include <charconv>
#include <format>
#include <map>

#include "assets/types/model_record.h"
#include "assets/types/shader_record.h"
#include "core/asset_id.h"
#include "install/big_endian.h"
#include "install/converters/converters.h"
#include "install/model_glb.h"
#include "install/model_image.h"
#include "install/model_vertices.h"
#include "install/model_shaders.h"
#include "install/shader_code.h"
#include "install/shader_material.h"
#include "install/shader_vertex.h"
#include "install/texture_files.h"

// A model becomes a .glb with its buffers and its shaders' data, a .json with everything else, and a .<n>.dds for the n-th
// TextureAsset among the JSON's objects. tools/assets/check_model.py does the same in Python.
namespace install
{
namespace
{
using assets::Json;

constexpr uint32_t kInstructionBytes = 12;
constexpr uint32_t kWaterVertexBytes = 12;

// A shader up to its microcode.
class ShaderSource : public assets::RecordSource
{
public:
    explicit ShaderSource(std::span<const uint8_t> data_) : data(data_) {}

    std::span<const uint8_t> Region(uint32_t region) const override
    {
        return region ? std::span<const uint8_t>() : data;
    }
    bool Pointer(uint32_t, uint32_t, Target*) const override { return false; }

private:
    std::span<const uint8_t> data;
};

uint32_t Number(const Json& item, std::string_view name)
{
    const Json* const value = item.Find(name);
    uint64_t number = 0;
    return value && value->GetUnsigned(&number) ? static_cast<uint32_t>(number) : 0;
}

// A pointer as ModelCodec writes it; 0 for null.
uint32_t Place(const Json& item, std::string_view name)
{
    const Json* const value = item.Find(name);
    uint32_t place = 0;
    if (value && value->GetKind() == Json::Kind::String && value->Text().starts_with("0x"))
        std::from_chars(value->Text().data() + 2, value->Text().data() + value->Text().size(), place, 16);
    return place;
}

Json PlaceText(uint32_t place)
{
    return Json::String(std::format("0x{:08x}", place));
}

std::vector<uint8_t> Reversed(std::span<const uint8_t> data, uint32_t valueBytes)
{
    std::vector<uint8_t> out(data.begin(), data.end());
    for (size_t i = 0; i + valueBytes <= out.size(); i += valueBytes)
        std::reverse(out.begin() + static_cast<ptrdiff_t>(i), out.begin() + static_cast<ptrdiff_t>(i + valueBytes));
    return out;
}

bool IsZero(std::span<const uint8_t> data)
{
    return std::all_of(data.begin(), data.end(), [](uint8_t byte) { return byte == 0; });
}

// The buffers of the .gpu part, in order. They must be apart from each other, with nothing between them.
bool FindBuffers(const Json& objects, const ModelImage& image, const std::map<uint32_t, VertexBuffer>& vertexBuffers,
                 std::vector<ModelBuffer>* out, std::string* why)
{
    std::map<uint32_t, const VertexBuffer*> verticesAt;
    for (const auto& [header, buffer] : vertexBuffers)
    {
        if (buffer.size)
            verticesAt[buffer.at] = &buffer;
    }
    std::map<uint32_t, ModelBuffer> found;
    bool isClear = true;
    const auto add = [&](uint32_t at, uint32_t size, ModelBuffer::Kind kind) {
        if (!size)
            return;
        const auto vertices = kind == ModelBuffer::Kind::Vertices ? verticesAt.find(at) : verticesAt.end();
        const VertexBuffer* const holds = vertices == verticesAt.end() ? nullptr : vertices->second;
        const ModelBuffer& known = found.try_emplace(at, ModelBuffer{at, size, kind, holds}).first->second;
        isClear = isClear && known.size == size && known.kind == kind && (holds || kind != ModelBuffer::Kind::Vertices);
    };
    for (size_t i = 0; i < objects.Count(); ++i)
    {
        const std::string& type = objects.At(i).Find("type")->Text();
        const Json* const items = objects.At(i).Find("items");
        for (size_t j = 0; items && j < items->Count(); ++j)
        {
            const Json& item = items->At(j);
            if (type == "RenderResourcesVertexBuffer")
                add(Place(item, "baseOffset"), Number(item, "length"), ModelBuffer::Kind::Vertices);
            else if (type == "RenderResourcesIndexBuffer")
                add(Place(item, "baseOffset"), Number(item, "length"), ModelBuffer::Kind::Indices);
            else if (type != "LevelWaterGrid")
                break;
            else if (Place(item, "vertices"))
                add(Place(item, "vertices"), Number(item, "vertexCount") * kWaterVertexBytes, ModelBuffer::Kind::Water);
        }
    }
    if (!isClear)
    {
        *why = "a model with a buffer that could be read in two ways";
        return false;
    }

    const auto data = image.Region(0);
    uint32_t last = image.PartAt(ModelImage::Gpu);
    const uint32_t end = last + image.PartSize(ModelImage::Gpu);
    for (const auto& [at, buffer] : found)
    {
        if (at < last || at > end || buffer.size > end - at || buffer.size % sizeof(uint16_t))
        {
            *why = std::format("a model whose buffer at +0x{:X} overlaps another or leaves .gpu", at);
            return false;
        }
        if (!IsZero(data.subspan(last, at - last)))
        {
            *why = std::format("a model with bytes before +0x{:X} that are in no buffer", at);
            return false;
        }
        last = at + buffer.size;
        out->push_back(buffer);
    }
    if (!IsZero(data.subspan(last, end - last)))
    {
        *why = std::format("a model with bytes from +0x{:X} on that are in no buffer", last);
        return false;
    }
    return true;
}

// Which shader of the port's stands for a model's, and the data it draws with, which those made for one shader have none of.
struct Replacement
{
    std::string name;
    std::vector<uint8_t> data;
};

template <typename T>
std::vector<uint8_t> BytesOf(const T& value)
{
    const auto* const bytes = reinterpret_cast<const uint8_t*>(&value);
    return {bytes, bytes + sizeof(value)};
}

bool FindReplacement(std::span<const uint8_t> shader, Replacement* out, std::string* why)
{
    ShaderCode code;
    if (!DecodeShader(shader, &code, why))
        return false;
    if (code.vertex)
    {
        render::ModelVertexShader kind{};
        render::ModelVertexData data{};
        if (!DescribeModelVertex(code, &kind, &data, why))
            return false;
        *out = {render::kModelVertexShaders[static_cast<uint32_t>(kind)], BytesOf(data)};
        return true;
    }

    const uint64_t hash = HashShaderCode(shader);
    for (const SpecialModelShader& special : SpecialModelShaders())
    {
        if (special.hash == hash)
        {
            *out = {special.name, {}};
            return true;
        }
    }
    Material material;
    render::MaterialData data{};
    if (!DescribeMaterial(code, &material, why))
        return false;
    if (!PackMaterial(material, &data))
    {
        *why = "a material with more than there's room for";
        return false;
    }
    *out = {"model", BytesOf(data)};
    return true;
}

// The shader's record, as a shader asset's, and what stands for its microcode.
bool ConvertModelShader(const ModelImage::Shader& shader, Json* record, Replacement* replacement, std::string* why)
{
    std::vector<uint8_t> whole = shader.header;
    whole.insert(whole.end(), shader.code.begin(), shader.code.end());
    const uint64_t programAt = shader.header.size() < assets::kShaderHeaderBytes ? whole.size() : BigU32(&whole[0x18]);
    const uint64_t codeAt = programAt + sizeof(uint32_t) > shader.header.size()
                                ? whole.size() + 1
                                : shader.header.size() + uint64_t{BigU32(&whole[programAt])};
    if (codeAt > whole.size() || (whole.size() - codeAt) % kInstructionBytes)
    {
        *why = "a model with a damaged shader";
        return false;
    }
    const std::span<const uint8_t> data(whole);
    const ShaderSource source(data.first(codeAt));
    assets::Codec codec(source, record);
    assets::VisitShaderRecord(codec, 0);
    codec.CheckCoverage();
    if (!codec.Ok())
    {
        *why = "a model's shader: " + codec.Problem();
        return false;
    }
    std::string problem;
    if (!FindReplacement(data, replacement, &problem))
    {
        *why = "a model's shader: " + problem;
        return false;
    }
    return true;
}

// Every pointer must have been visited, but for the textures', which the record's visitor follows by itself.
bool CheckPointers(const ModelImage& image, const assets::ModelCodec& codec, std::string* why)
{
    for (const auto& [slot, target] : image.Slots())
    {
        const bool inTexture =
            std::any_of(image.Textures().begin(), image.Textures().end(), [slot](const ModelImage::Texture& texture) {
                return slot >= texture.at && slot - texture.at < texture.size;
            });
        if (!inTexture && !codec.Slots().contains(slot))
        {
            *why = std::format("a model with an unknown pointer at +0x{:X}", slot);
            return false;
        }
    }
    return true;
}

bool ConvertTextures(const SourceAsset& asset, const Json& objects, const ModelImage& image, std::vector<Output>* out,
                     std::string* why)
{
    size_t index = 0;
    for (size_t i = 0; i < objects.Count(); ++i)
    {
        if (objects.At(i).Find("type")->Text() != "TextureAsset")
            continue;
        const uint32_t at = Place(objects.At(i), "at");
        const auto texture = std::find_if(image.Textures().begin(), image.Textures().end(),
                                          [at](const ModelImage::Texture& own) { return own.at == at; });
        TexturePixels pixels;
        if (texture == image.Textures().end())
        {
            *why = "a model with a texture that isn't one";
            return false;
        }
        if (!ConvertTextureFiles(asset, texture->source, std::format(".{}", index++), out, &pixels, why))
            return false;
    }
    if (index != image.Textures().size())
    {
        *why = "a model with a texture that nothing uses";
        return false;
    }
    return true;
}
} // namespace

bool ConvertModel(const SourceAsset& asset, std::vector<Output>* out, std::string* why)
{
    ModelImage image;
    if (!image.Build(asset, why))
        return false;
    Json data;
    assets::ModelCodec codec(image, assets::ModelKinds(), &data);
    codec.VisitObjects("objects", assets::kModelFirstKind);
    for (const ModelImage::Shader& shader : image.Shaders())
    {
        codec.Skip(shader.at, static_cast<uint32_t>(shader.code.size()));
        for (const uint32_t at : shader.objects)
            codec.Skip(at, static_cast<uint32_t>(shader.header.size()));
    }
    codec.Skip(image.PartAt(ModelImage::Gpu), image.PartSize(ModelImage::Gpu));
    codec.CheckCoverage();
    if (!codec.Ok())
    {
        *why = codec.Problem();
        return false;
    }
    const Json& objects = *data.Find("objects");
    std::map<uint32_t, VertexBuffer> vertexBuffers;
    std::vector<ModelBuffer> buffers;
    if (!CheckPointers(image, codec, why) || !ReadVertexBuffers(image, &vertexBuffers, why) ||
        !FindBuffers(objects, image, vertexBuffers, &buffers, why))
        return false;

    Json bufferList = Json::Array();
    std::vector<std::vector<uint8_t>> views;
    for (const ModelBuffer& buffer : buffers)
    {
        Json item = Json::Object();
        item.Set("at", PlaceText(buffer.at));
        item.Set("view", Json::Unsigned(views.size()));
        bufferList.Add(std::move(item));
        const uint32_t valueBytes = buffer.kind == ModelBuffer::Kind::Indices ? 2 : 4;
        views.push_back(buffer.vertices ? VerticesForPc(image, *buffer.vertices)
                                        : Reversed(image.Region(0).subspan(buffer.at, buffer.size), valueBytes));
    }
    Json shaderList = Json::Array();
    for (const ModelImage::Shader& shader : image.Shaders())
    {
        Json record;
        Replacement replacement;
        if (!ConvertModelShader(shader, &record, &replacement, why))
            return false;
        Json item = Json::Object();
        Json places = Json::Array();
        for (const uint32_t at : shader.objects)
            places.Add(PlaceText(at));
        item.Set("objects", std::move(places));
        item.Set("at", PlaceText(shader.at));
        item.Set("shader", Json::String(replacement.name));
        if (!replacement.data.empty())
        {
            item.Set("view", Json::Unsigned(views.size()));
            views.push_back(std::move(replacement.data));
        }
        item.Set("data", std::move(record));
        shaderList.Add(std::move(item));
    }

    const std::string id = std::format("0x{:08x}", asset.Id());
    std::vector<uint8_t> glb;
    std::vector<Output> textures;
    if (!WriteModelGlb(image, vertexBuffers, buffers, views, id, &glb, why) ||
        !ConvertTextures(asset, objects, image, &textures, why))
        return false;

    Json document = Json::Object();
    document.Set("asset", Json::String(id));
    document.Set("type", Json::String(AssetType_Get(AssetId_GetType(asset.Id()))->name));
    document.Set("size", Json::Unsigned(image.PartSize(ModelImage::Data)));
    document.Set("gpuSize", Json::Unsigned(image.PartSize(ModelImage::Gpu)));
    document.Set("recordSize", Json::Unsigned(image.RecordSize()));
    document.Set("data", std::move(data));
    document.Set("buffers", std::move(bufferList));
    document.Set("shaders", std::move(shaderList));
    out->push_back({".glb", std::move(glb)});
    out->push_back({".json", TextBytes(document.Dump())});
    for (Output& texture : textures)
        out->push_back(std::move(texture));
    return true;
}
} // namespace install
