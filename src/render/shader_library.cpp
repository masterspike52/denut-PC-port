#include "render/shader_library.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <unordered_map>

#include "render/material.h"
#include "render/shader_table.h"

namespace render
{
namespace
{
constexpr uint32_t kVertexBit = 1; // below an asset's id in the map's keys

std::span<const uint8_t> ResourceData(uint16_t number)
{
    const HRSRC place = ::FindResourceW(nullptr, MAKEINTRESOURCEW(number), MAKEINTRESOURCEW(10)); // RT_RCDATA
    const HGLOBAL data = place ? ::LoadResource(nullptr, place) : nullptr;
    if (!data)
        return {};
    return {static_cast<const uint8_t*>(::LockResource(data)), ::SizeofResource(nullptr, place)};
}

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

    void AddMaterials()
    {
        const auto found = byName.find("model");
        const std::span<const uint8_t> file = ResourceData(kMaterialShadersResource);
        MaterialShadersHeader header{};
        if (found == byName.end())
            return;
        model = found->second;
        if (file.size() >= sizeof(header))
            std::memcpy(&header, file.data(), sizeof(header));
        if (header.magic != kMaterialShadersMagic)
            return;
        byMaterial.reserve(header.count);
        materials.reserve(header.count);
        firstMaterials = std::min(header.firstCount, header.count);
        for (uint32_t i = 0; i < header.count; ++i)
        {
            MaterialShader shader;
            std::memcpy(&shader, file.data() + sizeof(header) + i * sizeof(shader), sizeof(shader));
            Program program = *model;
            program.code = file.subspan(shader.offset, shader.size);
            program.tested = file.subspan(shader.testedOffset, shader.testedSize);
            program.general = model;
            materials.push_back(&byMaterial.emplace(shader.structure, std::move(program)).first->second);
        }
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
            program.code = ResourceData(shader.resource);
            if (shader.stage == Stage::Pixel)
                program.tested = ResourceData(shader.resource + 1);
            if (!ReadShaderBindings(program.code, &program))
                continue;
            const Program* const added = &programs.emplace_back(std::move(program));
            byName.emplace(added->name, added);
            for (const uint32_t asset : assets.subspan(shader.firstAsset, shader.assetCount))
                byAsset.emplace(AssetKey(asset, shader.stage == Stage::Vertex), added);
        }
        AddMaterials();
    }
};

const Library& TheLibrary()
{
    static const Library library;
    return library;
}
} // namespace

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

std::vector<std::span<const uint8_t>> ModelPixelShaders(uint32_t* firstCount)
{
    const Library& library = TheLibrary();
    std::vector<std::span<const uint8_t>> all;
    for (const Program& program : library.programs)
    {
        if (program.stage == Stage::Pixel && program.name.starts_with("model"))
            all.insert(all.end(), {program.code, program.tested});
    }
    const std::span<const Program* const> materials = library.materials;
    for (const Program* const program : materials.first(library.firstMaterials))
        all.push_back(program->code);
    for (const Program* const program : materials.first(library.firstMaterials)) // few draw with the alpha test
        all.push_back(program->tested);
    *firstCount = static_cast<uint32_t>(all.size());
    for (const Program* const program : materials.subspan(library.firstMaterials))
        all.insert(all.end(), {program->code, program->tested});
    return all;
}

ShaderId ShaderObjects::Get(const Program& program, bool tested)
{
    const std::span<const uint8_t> code = tested ? program.tested : program.code;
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
