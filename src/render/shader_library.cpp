#include "render/shader_library.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>

#include "core/packed_bytes.h"
#include "render/material.h"
#include "render/shader_resources.h"
#include "render/shader_table.h"

namespace render
{
namespace
{
constexpr uint32_t kVertexBit = 1; // below an asset's id in the map's keys

uint64_t AssetKey(uint32_t assetId, bool vertex)
{
    return uint64_t{assetId} << 1 | (vertex ? kVertexBit : 0);
}

struct Library
{
    std::vector<Program> programs; // never added to once they're all in, as the maps and the game point at them
    std::unordered_map<std::string_view, const Program*> byName;
    std::unordered_map<uint64_t, const Program*> byAsset;
    std::unordered_map<uint64_t, Program> byMaterial; // by the hash of its structure
    std::vector<const Program*> materials;            // as the file has them
    size_t firstMaterials = 0;
    const Program* model = nullptr;

    std::unique_ptr<uint8_t[]> materialCode[kShaderCodeCount]; // unpacked, of the kinds that are drawn with

    // Both files have the same materials in the same order, as the same tool makes them from the same models. Which
    // there are is all in the first block; they have the general code until UnpackMaterials gives them theirs.
    void AddMaterials()
    {
        const PackedBlocks packed(ShaderResource(kMaterialShadersResource));
        const std::unique_ptr<uint8_t[]> bytes = std::make_unique_for_overwrite<uint8_t[]>(packed.Size());
        const std::span<uint8_t> file(bytes.get(), packed.Size());
        if (!model || !packed.UnpackBlock(0, file))
            return;
        const MaterialShadersHeader header = HeaderOf(file);
        byMaterial.reserve(header.count);
        materials.reserve(header.count);
        firstMaterials = std::min(header.firstCount, header.count);
        for (uint32_t i = 0; i < header.count; ++i)
        {
            const auto [added, isNew] = byMaterial.try_emplace(ShaderAt(file, i).structure, *model);
            added->second.general = model;
            if (isNew)
                materials.push_back(&added->second);
        }
    }

    void UnpackMaterials(ShaderCode kind)
    {
        const auto place = static_cast<size_t>(kind);
        if (materialCode[place])
            return;
        const PackedBlocks packed(
            ShaderResource(kind == ShaderCode::Dxbc ? kMaterialShadersResource : kMaterialVulkanShadersResource));
        materialCode[place] = std::make_unique_for_overwrite<uint8_t[]>(packed.Size());
        const std::span<uint8_t> file(materialCode[place].get(), packed.Size());
        const bool isGood = packed.Size() && packed.Unpack(file);
        const uint32_t count = isGood ? HeaderOf(file).count : 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            const MaterialShader shader = ShaderAt(file, i);
            const auto found = byMaterial.find(shader.structure);
            if (found == byMaterial.end())
                continue;
            found->second.code[place] = file.subspan(shader.offset, shader.size);
            found->second.tested[place] = file.subspan(shader.testedOffset, shader.testedSize);
        }
    }

    static MaterialShadersHeader HeaderOf(std::span<const uint8_t> file)
    {
        MaterialShadersHeader header{};
        if (file.size() >= sizeof(header))
            std::memcpy(&header, file.data(), sizeof(header));
        return header.magic == kMaterialShadersMagic ? header : MaterialShadersHeader{};
    }

    static MaterialShader ShaderAt(std::span<const uint8_t> file, uint32_t index)
    {
        MaterialShader shader;
        std::memcpy(&shader, &file[sizeof(MaterialShadersHeader) + index * sizeof(shader)], sizeof(shader));
        return shader;
    }

    Library()
    {
        const std::span<const CompiledShader> shaders = CompiledShaders();
        const std::span<const uint32_t> assets = CompiledShaderAssets();
        programs.reserve(shaders.size());
        for (const CompiledShader& shader : shaders)
        {
            Program program;
            program.name = shader.name;
            program.stage = shader.stage;
            program.isBlank = program.name == "particles_pixel.White";
            for (uint16_t kind = 0; kind < kShaderCodeCount; ++kind)
            {
                const auto resource = static_cast<uint16_t>(shader.resource + kind * kVulkanResources);
                program.code[kind] = ShaderResource(resource);
                if (shader.stage == Stage::Pixel)
                    program.tested[kind] = ShaderResource(resource + 1);
            }
            if (!ReadShaderBindings(program.Code(ShaderCode::Dxbc, false), &program))
                continue;
            const Program* const added = &programs.emplace_back(std::move(program));
            byName.emplace(added->name, added);
            for (const uint32_t asset : assets.subspan(shader.firstAsset, shader.assetCount))
                byAsset.emplace(AssetKey(asset, shader.stage == Stage::Vertex), added);
        }
        for (Program& program : programs)
        {
            if (const auto other = byName.find(std::string(program.name) + "OfSamples"); other != byName.end())
                program.ofSamples = other->second;
        }
        const auto found = byName.find("model");
        model = found == byName.end() ? nullptr : found->second;
        AddMaterials();
    }
};

Library& TheLibrary()
{
    static Library library;
    return library;
}
} // namespace

void UnpackMaterials(ShaderCode kind)
{
    TheLibrary().UnpackMaterials(kind);
}

const Program* FindProgram(std::string_view name)
{
    const Library& library = TheLibrary();
    const auto found = library.byName.find(name);
    return found == library.byName.end() ? nullptr : found->second;
}

const Program* FindMaterialProgram(const MaterialData& material)
{
    const Library& library = TheLibrary();
    const auto found = library.byMaterial.find(HashOf(StructureOf(material)));
    return found == library.byMaterial.end() ? library.model : &found->second;
}

const Program* FindAssetProgram(uint32_t assetId, bool vertex)
{
    const Library& library = TheLibrary();
    const auto found = library.byAsset.find(AssetKey(assetId, vertex));
    return found == library.byAsset.end() ? nullptr : found->second;
}

std::vector<std::span<const uint8_t>> AllPixelShaders(ShaderCode kind, uint32_t* firstCount)
{
    const Library& library = TheLibrary();
    std::vector<std::span<const uint8_t>> all;
    for (const Program& program : library.programs)
    {
        if (program.stage == Stage::Pixel && program.name.starts_with("model"))
            all.insert(all.end(), {program.Code(kind, false), program.Code(kind, true)});
    }
    const std::span<const Program* const> materials = library.materials;
    for (const Program* const program : materials.first(library.firstMaterials))
        all.push_back(program->Code(kind, false));
    for (const Program* const program : materials.first(library.firstMaterials)) // few draw with the alpha test
        all.push_back(program->Code(kind, true));
    for (const Program& program : library.programs) // the towns' ground needs these, and they take the longest
    {
        if (program.ofSamples)
            all.push_back(program.ofSamples->Code(kind, false));
    }
    *firstCount = static_cast<uint32_t>(all.size());
    for (const Program& program : library.programs)
    {
        if (program.stage == Stage::Pixel && !program.name.starts_with("model"))
            all.insert(all.end(), {program.Code(kind, false), program.Code(kind, true)});
    }
    for (const Program* const program : materials.subspan(library.firstMaterials))
        all.insert(all.end(), {program->Code(kind, false), program->Code(kind, true)});
    return all;
}

std::vector<const Program*> MemoryPrograms()
{
    std::vector<const Program*> all;
    for (const Program& program : TheLibrary().programs)
    {
        if (program.stage == Stage::Vertex && !program.memory.empty())
            all.push_back(&program);
    }
    return all;
}

ShaderId ShaderObjects::Get(const Program& program, bool tested)
{
    const std::span<const uint8_t> code = program.Code(m_backend.TakesCode(), tested);
    if (code.empty())
        return ShaderId::None;
    const auto key = reinterpret_cast<uintptr_t>(code.data());
    if (const ShaderId* const found = m_shaders.Find(key))
        return *found;
    const std::lock_guard lock(m_sharing.mutex);
    if (const ShaderId* const added = m_shaders.FindAdded(key))
        return *added;
    return m_shaders.Add(key, m_backend.CreateShader(program.stage, code));
}

ShaderId ShaderObjects::Get(std::string_view name)
{
    return Get(*FindProgram(name));
}

LayoutId ShaderObjects::Layout(const std::vector<LayoutElement>& elements, ShaderId shader)
{
    if (elements.empty())
        return LayoutId::None;
    thread_local LayoutKey key; // kept for its memory
    key.first = shader;
    key.second.clear();
    for (const LayoutElement& element : elements) // the shader says which semantics they are
    {
        key.second.push_back(element.format);
        key.second.push_back(element.stream << 16 | element.offset);
    }
    if (const LayoutId* const found = m_layouts.Find(key))
        return *found;
    const std::lock_guard lock(m_sharing.mutex);
    if (const LayoutId* const added = m_layouts.FindAdded(key))
        return *added;
    return m_layouts.Add(key, m_backend.CreateLayout(elements, shader));
}

void ShaderObjects::EndSharing()
{
    m_shaders.EndSharing();
    m_layouts.EndSharing();
}
} // namespace render
