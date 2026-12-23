#include "install/model_glb.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <compare>
#include <format>
#include <map>
#include <set>
#include <utility>

#include "assets/json.h"
#include "install/big_endian.h"
#include "install/glb.h"

// The structs read here are those of game/model_instance.h and game/draw_context.cpp.
namespace install
{
namespace
{
using assets::Json;

constexpr uint32_t kGraphChunk = 30;
constexpr uint32_t kPassesChunk = 10;
constexpr uint32_t kPassCount = 8;
constexpr uint32_t kNoObject = 0xFFFFFFFF;
constexpr uint32_t kNoBone = 0xFFFF;
constexpr uint32_t kIndex16 = 1; // D3DFMT_INDEX16 as an index buffer has it
constexpr uint32_t kTensLimit = 512; // half of what 10 bits hold

float HalfToFloat(uint16_t half)
{
    const uint32_t sign = static_cast<uint32_t>(half & 0x8000) << 16;
    const uint32_t exponent = half >> 10 & 31;
    const uint32_t mantissa = half & 0x3FF;
    if (exponent == 31)
        return std::bit_cast<float>(sign | 0x7F800000 | mantissa << 13);
    const float value = exponent ? std::ldexp(static_cast<float>(mantissa | 0x400), static_cast<int>(exponent) - 25)
                                 : std::ldexp(static_cast<float>(mantissa), -24);
    return sign ? -value : value;
}

Json List(std::span<const uint32_t> values)
{
    Json list = Json::Array();
    for (const uint32_t value : values)
        list.Add(Json::Unsigned(value));
    return list;
}

struct IndexBuffer
{
    uint32_t at;
    uint32_t size;
};

struct Bone
{
    std::string name;
    std::array<float, 3> offset;   // from its parent
    std::array<float, 3> position; // in the model, for the vertices
    uint32_t parent;               // kNoBone for none
};

struct Draw
{
    uint32_t vertices; // the buffers' headers
    uint32_t indices;
    std::vector<uint32_t> ids; // of the objects that must be shown
    uint32_t count;
    std::string material; // empty for none
};

struct Attributes
{
    std::vector<std::pair<std::string, uint32_t>> accessors;
    uint32_t vertices = 0;
    bool isSkinned = false;
};

struct Mesh
{
    std::string name;
    Json primitives = Json::Array();
    bool isSkinned = false;
    bool isFar = false;
};

class ModelMeshes
{
public:
    ModelMeshes(const ModelImage& image_, const std::map<uint32_t, VertexBuffer>& vertexBuffers_,
                std::string_view name_, std::string* why_)
        : image(image_), vertexBuffers(vertexBuffers_), name(name_), why(why_)
    {
    }

    bool Read()
    {
        graph = image.Word(image.Chunk(kGraphChunk));
        passes = image.Chunk(kPassesChunk);
        ReadObjects();
        ReadMaterials();
        return ReadIndexBuffers() && ReadBones() && ReadDraws();
    }

    void AddViews(std::span<const ModelBuffer> buffers, std::span<const std::vector<uint8_t>> blobs)
    {
        for (size_t i = 0; i < blobs.size(); ++i)
        {
            const bool isBuffer = i < buffers.size();
            if (isBuffer && buffers[i].kind == ModelBuffer::Kind::Indices)
                views[buffers[i].at] = glb.AddView(blobs[i], GlbWriter::Target::Indices);
            else if (isBuffer && buffers[i].vertices) // morph targets too
                views[buffers[i].at] = glb.AddView(blobs[i], GlbWriter::Target::Vertices, buffers[i].vertices->stride);
            else
                glb.AddView(blobs[i]);
        }
    }

    bool Write(std::vector<uint8_t>* out)
    {
        for (const Draw& draw : draws)
        {
            if (draw.count && !AddPrimitive(draw))
                return false;
        }
        *out = glb.Finish(Document());
        return true;
    }

private:
    bool Fail(std::string_view problem)
    {
        *why = problem;
        return false;
    }

    // Every object's name, and which are only drawn from further away than the first level of detail.
    void ReadObjects()
    {
        const uint32_t objects = image.Word(graph + 0x28);
        const uint32_t count = objects ? image.Word(objects) : 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t at = image.Word(objects + 0x04) + i * 0x50;
            const uint32_t text = image.Word(at + 0x04);
            objectNames[image.Word(at + 0x08)] = text ? image.Text(text) : std::string();
        }
        std::set<uint32_t> firstLevel;
        const uint32_t groups = image.Word(graph + 0x140);
        for (uint32_t i = 0; i < groups; ++i)
        {
            const uint32_t group = image.Word(graph + 0x144) + i * 0x14;
            const uint32_t levels = image.Word(group);
            for (uint32_t level = 0; level < levels; ++level)
            {
                const uint32_t entry = image.Word(group + 0x04) + level * 0x10;
                const uint32_t shown = image.Word(entry + 0x08);
                for (uint32_t j = 0; j < shown; ++j)
                {
                    const uint32_t object = image.Word(image.Word(entry + 0x0C) + j * 4);
                    (level ? farObjects : firstLevel).insert(image.Word(object + 0x08));
                }
            }
        }
        for (const uint32_t id : firstLevel)
            farObjects.erase(id);
    }

    // A "shader_" property leads to where each style of the shader has its textures in the instance's data.
    void ReadMaterials()
    {
        const uint32_t properties = image.Word(graph + 0x20);
        const uint32_t count = properties ? image.Word(properties) : 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t at = image.Word(properties + 0x04) + i * 0x0C;
            const uint32_t text = image.Word(at);
            const std::string property = text ? image.Text(text) : std::string();
            if (!property.starts_with("shader_"))
                continue;
            const uint32_t shader = image.Word(at + 0x08);
            const uint32_t styles = image.Word(shader + 0x04);
            for (uint32_t j = 0; j < styles; ++j)
                materialAt[image.Word(image.Word(shader) + j * 8)] = property;
        }
    }

    bool ReadIndexBuffers()
    {
        const uint32_t resources = image.Word(graph + 0xFC);
        const uint32_t indexCount = image.Word(resources + 0x34);
        for (uint32_t i = 0; i < indexCount; ++i)
        {
            const uint32_t at = image.Word(resources + 0x30) + i * 0x10;
            if (image.Word(at + 0x0C) != kIndex16)
                return Fail("a model with an index buffer that isn't of 16 bits");
            indexBuffers[image.Word(at)] = {image.Word(at + 0x04), image.Word(at + 0x08)};
        }
        return true;
    }

    std::array<float, 3> Floats3(uint32_t at) const
    {
        return {std::bit_cast<float>(image.Word(at)), std::bit_cast<float>(image.Word(at + 4)),
                std::bit_cast<float>(image.Word(at + 8))};
    }

    bool ReadBones()
    {
        const uint32_t skeleton = image.Word(graph + 0x104);
        const uint32_t count = skeleton ? image.Word(skeleton + 0x18) & 0xFFFF : 0;
        const uint32_t properties = count ? image.Word(skeleton + 0x20) : 0;
        const uint32_t named = properties ? image.Word(properties) : 0;
        std::map<uint32_t, std::string> boneNames;
        for (uint32_t i = 0; i < named; ++i)
        {
            const uint32_t at = image.Word(properties + 0x04) + i * 0x0C;
            boneNames[image.Word(at + 0x08)] = image.Text(image.Word(at));
        }
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t at = image.Word(skeleton + 0x2C) + i * 0x34;
            const uint32_t parent = image.Word(at + 0x28) >> 16;
            if (parent != kNoBone && parent >= i)
                return Fail("a model with a bone before its parent");
            bones.push_back({boneNames[i], Floats3(at), Floats3(at + 0x0C), parent});
        }
        return true;
    }

    // One for each pair of buffers, as every pass has items of its own for the same ones.
    bool ReadDraws()
    {
        std::map<std::pair<uint32_t, uint32_t>, size_t> known;
        for (uint32_t pass = 0; pass < kPassCount; ++pass)
        {
            const uint32_t entries = image.Word(passes + pass * 8 + 0x04);
            for (uint32_t i = 0; i < entries; ++i)
            {
                const uint32_t entry = image.Word(passes + pass * 8) + i * 0x10;
                const uint32_t items = image.Word(entry + 0x08);
                for (uint32_t j = 0; j < items; ++j)
                {
                    if (!ReadItem(entry, image.Word(entry + 0x0C) + j * 0x20, &known))
                        return false;
                }
            }
        }
        return true;
    }

    bool ReadItem(uint32_t entry, uint32_t item, std::map<std::pair<uint32_t, uint32_t>, size_t>* known)
    {
        const uint32_t index = image.Word(item + 0x1C);
        const uint32_t buffer = image.Word(image.Word(item));
        const uint32_t count = image.Word(index + 0x04);
        const auto [it, isNew] = known->try_emplace({buffer, image.Word(index)}, draws.size());
        if (isNew)
        {
            Draw draw = {buffer, image.Word(index), {}, count, {}};
            const uint32_t ids = image.Word(entry);
            for (uint32_t i = 0; i < ids; ++i)
                draw.ids.push_back(image.Word(image.Word(entry + 0x04) + i * 4));
            draws.push_back(std::move(draw));
        }
        Draw& draw = draws[it->second];
        if (draw.count != count)
            return Fail("a model with an index buffer of two counts");
        const uint32_t textures = image.Word(image.Word(item + 0x18) + 0x04);
        if (textures && draw.material.empty())
        {
            const auto material = materialAt.find(image.Word(textures));
            if (material != materialAt.end())
                draw.material = material->second;
        }
        return true;
    }

    // What a value is follows from its format and order. Models without bones have the shaders' usages to prove it,
    // while in those with bones, whose buffers have the same order, the usages are shifted by one.
    bool ReadAttributes(uint32_t header, Attributes* out)
    {
        const VertexBuffer& buffer = vertexBuffers.at(header);
        const uint32_t stride = buffer.stride;
        const auto view = views.find(buffer.at);
        if (!buffer.size || view == views.end())
            return Fail("a model that draws a vertex buffer without vertices");
        const uint8_t* const bytes = &image.Region(0)[buffer.at];
        const uint32_t count = buffer.size / stride;
        out->vertices = count;

        std::vector<uint16_t> joints;
        uint32_t weightsAt = 0;
        uint32_t tens = 0;
        uint32_t sets = 0;
        uint32_t colors = 0;
        for (const auto& [offset, format] : buffer.formats)
        {
            const auto at = [&](uint32_t vertex) { return bytes + size_t{vertex} * stride + offset; };
            const auto addBytes = [&] {
                return glb.AddValues({view->second, offset, kGltfU8, count, 4, true});
            };
            std::vector<float> values;
            switch (format)
            {
            case ShaderFormat_16_16_16_16_Float:
            case ShaderFormat_32_32_32_Float:
                if (offset)
                    return Fail("a model with a second position");
                for (uint32_t i = 0; i < count; ++i)
                {
                    for (uint32_t j = 0; j < 3; ++j)
                        values.push_back(format == ShaderFormat_32_32_32_Float ? BigF32(at(i) + j * 4)
                                                                               : HalfToFloat(BigU16(at(i) + j * 2)));
                }
                if (!std::all_of(values.begin(), values.end(), [](float value) { return std::isfinite(value); }))
                    return Fail("a model with a position that isn't finite");
                out->accessors.push_back(
                    {"POSITION", format == ShaderFormat_32_32_32_Float
                                     ? glb.AddValues({view->second, offset, kGltfF32, count, 3, false}, values)
                                     : glb.AddBounded(values, 3, GlbWriter::Target::Vertices)});
                break;
            case ShaderFormat_16_16_16_16:
                for (uint32_t i = 0; i < count; ++i)
                {
                    for (uint32_t j = 0; j < 4; ++j)
                        joints.push_back(BigU16(at(i) + j * 2));
                }
                weightsAt = offset + VertexFormatBytes(format);
                break;
            case ShaderFormat_8_8_8_8:
                if (joints.empty() || offset != weightsAt)
                {
                    out->accessors.push_back({std::format("COLOR_{}", colors++), addBytes()});
                    break;
                }
                for (uint32_t i = 0; i < count; ++i)
                {
                    for (uint32_t j = 0; j < 4; ++j)
                    {
                        uint16_t& joint = joints[size_t{i} * 4 + j];
                        if (!at(i)[3 - j]) // the first weight is the word's low byte
                            joint = 0;
                        else if (joint >= bones.size())
                            return Fail("a model with a vertex of a bone that isn't there");
                    }
                }
                out->isSkinned = true;
                out->accessors.push_back({"JOINTS_0", glb.Add(joints, 4, GlbWriter::Target::Vertices)});
                out->accessors.push_back({"WEIGHTS_0", addBytes()});
                break;
            case ShaderFormat_2_10_10_10:
                if (tens++) // the binormal and the tangent
                    break;
                for (uint32_t i = 0; i < count; ++i)
                    AddNormal(BigU32(at(i)), &values);
                out->accessors.push_back({"NORMAL", glb.Add(values, 3, GlbWriter::Target::Vertices)});
                break;
            case ShaderFormat_16_16_Float:
                for (uint32_t i = 0; i < count; ++i)
                {
                    for (uint32_t j = 0; j < 2; ++j)
                        values.push_back(HalfToFloat(BigU16(at(i) + j * 2)));
                }
                out->accessors.push_back(
                    {std::format("TEXCOORD_{}", sets++), glb.Add(values, 2, GlbWriter::Target::Vertices)});
                break;
            default:
                return Fail("a model with a vertex value of another format");
            }
        }
        if (out->accessors.empty() || out->accessors.front().first != "POSITION")
            return Fail("a model with vertices without a position");
        return true;
    }

    // Three signed values of 10 bits, x the lowest. glTF wants its length to be 1.
    static void AddNormal(uint32_t word, std::vector<float>* out)
    {
        float normal[3];
        for (uint32_t i = 0; i < 3; ++i)
            normal[i] = static_cast<float>(static_cast<int32_t>((word >> i * 10 & 1023) ^ kTensLimit) -
                                           static_cast<int32_t>(kTensLimit));
        const float length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
        for (uint32_t i = 0; i < 3; ++i)
            out->push_back(length > 0.0f ? normal[i] / length : i == 2 ? 1.0f : 0.0f);
    }

    // The indices of the first instance: a graph drawn in batches has each once for every instance, times their count.
    bool AddIndices(const Draw& draw, uint32_t vertices, uint32_t* out)
    {
        const IndexBuffer buffer = indexBuffers[draw.indices];
        const uint32_t instances = image.Word(passes + 0x84);
        const auto view = views.find(buffer.at);
        const auto data = image.Region(0);
        if (view == views.end() || !instances || uint64_t{draw.count} * instances * sizeof(uint16_t) != buffer.size ||
            uint64_t{buffer.at} + buffer.size > data.size())
            return Fail("a model with an index buffer of another size");
        std::vector<uint16_t> values;
        for (uint32_t i = 0; i < draw.count; ++i)
        {
            const uint16_t value = BigU16(&data[buffer.at + size_t{i} * sizeof(uint16_t)]);
            if (value % instances || value / instances >= vertices)
                return Fail("a model with an index past its vertices");
            values.push_back(static_cast<uint16_t>(value / instances));
        }
        *out = instances == 1 ? glb.AddValues({view->second, 0, kGltfU16, draw.count, 1, false})
                              : glb.Add(values, 1, GlbWriter::Target::Indices);
        return true;
    }

    // The draws of an object make a mesh, apart from those with bones and those for further away.
    bool AddPrimitive(const Draw& draw)
    {
        const auto [cached, isNew] = attributes.try_emplace(draw.vertices);
        if (isNew && !ReadAttributes(draw.vertices, &cached->second))
            return false;
        const Attributes& own = cached->second;
        uint32_t indices = 0;
        if (!AddIndices(draw, own.vertices, &indices))
            return false;
        Json primitive = Json::Object();
        Json& list = primitive.Set("attributes", Json::Object());
        for (const auto& [semantic, accessor] : own.accessors)
            list.Set(semantic, Json::Unsigned(accessor));
        primitive.Set("indices", Json::Unsigned(indices));
        if (!draw.material.empty())
        {
            const auto material = std::find(materials.begin(), materials.end(), draw.material);
            primitive.Set("material", Json::Unsigned(static_cast<uint64_t>(material - materials.begin())));
            if (material == materials.end())
                materials.push_back(draw.material);
        }

        const uint32_t object = draw.ids.empty() ? kNoObject : draw.ids.back(); // the ones before are its parents
        const bool isFar =
            std::any_of(draw.ids.begin(), draw.ids.end(), [this](uint32_t id) { return farObjects.contains(id); });
        const auto [group, isNewMesh] = meshAt.try_emplace({object, own.isSkinned, isFar}, meshes.size());
        if (isNewMesh)
        {
            const auto named = objectNames.find(object);
            const bool hasName = named != objectNames.end() && !named->second.empty();
            Mesh mesh;
            mesh.name = hasName ? named->second : name;
            mesh.isSkinned = own.isSkinned;
            mesh.isFar = isFar;
            meshes.push_back(std::move(mesh));
        }
        meshes[group->second].primitives.Add(std::move(primitive));
        return true;
    }

    // The bones' root and the bones come first, then a node for each mesh. The "near" scene is what's drawn up close.
    Json Document()
    {
        Json nodes = Json::Array();
        std::vector<uint32_t> upClose;
        std::vector<uint32_t> all;
        if (!bones.empty())
        {
            AddBones(&nodes);
            upClose.push_back(0);
            all.push_back(0);
        }
        Json meshList = Json::Array();
        for (Mesh& mesh : meshes)
        {
            const auto node = static_cast<uint32_t>(nodes.Count());
            all.push_back(node);
            if (!mesh.isFar)
                upClose.push_back(node);
            Json item = Json::Object();
            item.Set("name", Json::String(mesh.name));
            item.Set("mesh", Json::Unsigned(meshList.Count()));
            if (mesh.isSkinned)
                item.Set("skin", Json::Unsigned(0));
            nodes.Add(std::move(item));
            Json own = Json::Object();
            own.Set("name", Json::String(mesh.name));
            own.Set("primitives", std::move(mesh.primitives));
            meshList.Add(std::move(own));
        }
        Json materialList = Json::Array();
        for (const std::string& material : materials)
        {
            Json item = Json::Object();
            item.Set("name", Json::String(material));
            materialList.Add(std::move(item));
        }

        Json document = Json::Object();
        Json asset = Json::Object();
        asset.Set("version", Json::String("2.0"));
        asset.Set("generator", Json::String("denut_install"));
        document.Set("asset", std::move(asset));
        document.Set("scene", Json::Unsigned(0));
        Json& scenes = document.Set("scenes", Json::Array());
        scenes.Add(Scene("near", upClose));
        if (all != upClose)
            scenes.Add(Scene("all", all));
        if (nodes.Count()) // glTF has no empty lists
            document.Set("nodes", std::move(nodes));
        if (meshList.Count())
            document.Set("meshes", std::move(meshList));
        if (materialList.Count())
            document.Set("materials", std::move(materialList));
        if (!bones.empty())
            document.Set("skins", Json::Array()).Add(Skin());
        return document;
    }

    static Json Scene(std::string_view sceneName, std::span<const uint32_t> nodes)
    {
        Json scene = Json::Object();
        scene.Set("name", Json::String(sceneName));
        if (!nodes.empty())
            scene.Set("nodes", List(nodes));
        return scene;
    }

    // As an anim's .glb has them: a bone is at its offset from its parent, without a rotation.
    void AddBones(Json* nodes) const
    {
        std::vector<std::vector<uint32_t>> children(bones.size() + 1);
        for (uint32_t i = 0; i < bones.size(); ++i)
            children[bones[i].parent == kNoBone ? 0 : bones[i].parent + 1].push_back(i + 1);
        for (size_t i = 0; i < children.size(); ++i)
        {
            Json node = Json::Object();
            node.Set("name", Json::String(i ? bones[i - 1].name : name));
            if (i)
            {
                Json& translation = node.Set("translation", Json::Array());
                for (const float value : bones[i - 1].offset)
                    translation.Add(Json::Float(value));
            }
            if (!children[i].empty())
                node.Set("children", List(children[i]));
            nodes->Add(std::move(node));
        }
    }

    Json Skin()
    {
        std::vector<float> matrices;
        std::vector<uint32_t> joints;
        for (const Bone& bone : bones)
        {
            const auto& at = bone.position;
            matrices.insert(matrices.end(), {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
                                             -at[0], -at[1], -at[2], 1.0f});
            joints.push_back(static_cast<uint32_t>(joints.size()) + 1);
        }
        Json skin = Json::Object();
        skin.Set("inverseBindMatrices", Json::Unsigned(glb.Add(matrices, 16)));
        skin.Set("skeleton", Json::Unsigned(0));
        skin.Set("joints", List(joints));
        return skin;
    }

    struct MeshKey
    {
        uint32_t object;
        bool isSkinned;
        bool isFar;
        auto operator<=>(const MeshKey&) const = default;
    };

    const ModelImage& image;
    const std::map<uint32_t, VertexBuffer>& vertexBuffers; // by the place of its header, as the index buffers
    std::string name;
    std::string* why;
    uint32_t graph = 0;
    uint32_t passes = 0;
    std::map<uint32_t, IndexBuffer> indexBuffers;
    std::map<uint32_t, std::string> objectNames; // by id
    std::set<uint32_t> farObjects;
    std::map<uint32_t, std::string> materialAt; // by the offset of its textures
    std::vector<Bone> bones;
    std::vector<Draw> draws;

    GlbWriter glb;
    std::map<uint32_t, uint32_t> views; // by the place of a buffer's bytes
    std::map<uint32_t, Attributes> attributes;
    std::vector<Mesh> meshes;
    std::map<MeshKey, size_t> meshAt;
    std::vector<std::string> materials;
};
} // namespace

bool WriteModelGlb(const ModelImage& image, const std::map<uint32_t, VertexBuffer>& vertexBuffers,
                   std::span<const ModelBuffer> buffers, std::span<const std::vector<uint8_t>> views,
                   std::string_view name, std::vector<uint8_t>* out, std::string* why)
{
    ModelMeshes meshes(image, vertexBuffers, name, why);
    if (!meshes.Read())
        return false;
    meshes.AddViews(buffers, views);
    return meshes.Write(out);
}
} // namespace install
