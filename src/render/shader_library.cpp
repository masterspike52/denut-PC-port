#include "render/shader_library.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include "core/packed_bytes.h"
#include "platform/platform.h"
#include "render/material.h"
#include "render/shader_code.h"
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

// The materials' shaders of one kind. Their blocks are unpacked when something begins to read them.
class MaterialCode
{
public:
    explicit MaterialCode(std::span<const uint8_t> resource)
        : m_packed(resource), m_bytes(std::make_unique_for_overwrite<uint8_t[]>(m_packed.Size())),
          m_blocks(m_packed.BlockCount())
    {
    }

    std::span<const uint8_t> Bytes() const { return {m_bytes.get(), static_cast<size_t>(m_packed.Size())}; }

    bool Has(std::span<const uint8_t> code) const
    {
        return !code.empty() && code.data() >= m_bytes.get() && code.data() < m_bytes.get() + m_packed.Size();
    }

    void Begin(std::span<const uint8_t> code)
    {
        std::unique_lock lock(m_mutex);
        for (uint32_t i = BlockOf(&code.front()); i <= BlockOf(&code.back()); ++i)
        {
            Block& block = m_blocks[i];
            ++block.users;
            m_unpacked.wait(lock, [&] { return block.state != State::Coming; });
            if (block.state == State::Unpacked)
                continue;
            block.state = State::Coming;
            lock.unlock();
            m_packed.UnpackBlock(i, {m_bytes.get(), static_cast<size_t>(m_packed.Size())});
            lock.lock();
            block.state = State::Unpacked;
            m_unpacked.notify_all();
        }
    }

    void End(std::span<const uint8_t> code)
    {
        const std::lock_guard lock(m_mutex);
        for (uint32_t i = BlockOf(&code.front()); i <= BlockOf(&code.back()); ++i)
        {
            --m_blocks[i].users;
            m_blocks[i].used = Clock::now();
        }
    }

    // One block at a time, as that takes a while.
    void DropUnused()
    {
        const std::lock_guard lock(m_mutex);
        const Clock::time_point now = Clock::now();
        for (size_t i = 0; i < m_blocks.size(); ++i)
        {
            Block& block = m_blocks[i];
            if (block.state != State::Unpacked || block.users || now - block.used < kUnused)
                continue;
            const size_t at = i * PackedBlocks::kBlockBytes;
            platform::EmptyPages(&m_bytes[at], std::min<size_t>(PackedBlocks::kBlockBytes, m_packed.Size() - at));
            block.state = State::Packed;
            return;
        }
    }

private:
    using Clock = std::chrono::steady_clock;

    enum class State : uint8_t
    {
        Packed,
        Coming, // a thread is unpacking it
        Unpacked,
    };

    struct Block
    {
        State state = State::Packed;
        uint32_t users = 0;
        Clock::time_point used{};
    };

    static constexpr std::chrono::seconds kUnused{10};

    uint32_t BlockOf(const uint8_t* at) const
    {
        return static_cast<uint32_t>((at - m_bytes.get()) / PackedBlocks::kBlockBytes);
    }

    const PackedBlocks m_packed;
    const std::unique_ptr<uint8_t[]> m_bytes;
    std::mutex m_mutex; // for the rest
    std::condition_variable m_unpacked;
    std::vector<Block> m_blocks;
};

struct Library
{
    std::vector<Program> programs; // never added to once they're all in, as the maps and the game point at them
    std::unordered_map<std::string_view, const Program*> byName;
    std::unordered_map<uint64_t, const Program*> byAsset;
    std::unordered_map<uint64_t, Program> byMaterial; // by the hash of its structure
    std::vector<const Program*> materials;            // as the file has them
    size_t firstMaterials = 0;
    const Program* model = nullptr;

    std::unique_ptr<MaterialCode> materialCode[kShaderCodeCount]; // of the kinds that are drawn with

    // Each kind's file has the same materials in the same order, as the same tool makes them from the same models. Which
    // there are is all in the first block; they have the general code until OpenMaterials gives them theirs.
    void AddMaterials()
    {
        constexpr ShaderCode kKinds[] = {ShaderCode::Dxbc, ShaderCode::Spirv, ShaderCode::Metal};
        const auto found = std::ranges::find_if(kKinds, [](ShaderCode kind) { return !MaterialsOf(kind).empty(); });
        if (found == std::end(kKinds))
            return;
        const PackedBlocks packed(MaterialsOf(*found));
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

    void OpenMaterials(ShaderCode kind)
    {
        const auto place = static_cast<size_t>(kind);
        if (materialCode[place])
            return;
        materialCode[place] = std::make_unique<MaterialCode>(MaterialsOf(kind));
        MaterialCode& code = *materialCode[place];
        const std::span<const uint8_t> file = code.Bytes();
        if (file.empty())
            return;
        const std::span<const uint8_t> first = file.first(std::min<size_t>(file.size(), PackedBlocks::kBlockBytes));
        code.Begin(first);
        const uint32_t count = HeaderOf(file).count;
        for (uint32_t i = 0; i < count; ++i)
        {
            const MaterialShader shader = ShaderAt(file, i);
            const auto found = byMaterial.find(shader.structure);
            if (found == byMaterial.end())
                continue;
            found->second.code[place] = file.subspan(shader.offset, shader.size);
            found->second.tested[place] = file.subspan(shader.testedOffset, shader.testedSize);
        }
        code.End(first);
    }

    MaterialCode* Holder(std::span<const uint8_t> code) const
    {
        const auto found = std::find_if(std::begin(materialCode), std::end(materialCode),
                                        [&](const std::unique_ptr<MaterialCode>& kind) { return kind && kind->Has(code); });
        return found == std::end(materialCode) ? nullptr : found->get();
    }

    static std::span<const uint8_t> MaterialsOf(ShaderCode kind)
    {
        return ShaderResource(MaterialsResource(kind));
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
            program.isForRays = shader.isForRays;
            for (uint16_t kind = 0; kind < kShaderCodeCount; ++kind)
            {
                const auto resource = static_cast<uint16_t>(shader.resource + kind * kCodeResources);
                program.code[kind] = ShaderResource(resource);
                if (shader.stage == Stage::Pixel)
                    program.tested[kind] = ShaderResource(resource + 1);
            }
            if (!shader.isForRays && !ReadShaderBindings(program.Code(kDescribedCode, false), &program))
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

ShaderCodeUse::ShaderCodeUse(std::span<const uint8_t> code) : m_code(code)
{
    if (MaterialCode* const holder = TheLibrary().Holder(code))
        holder->Begin(code);
}

ShaderCodeUse::~ShaderCodeUse()
{
    if (MaterialCode* const holder = TheLibrary().Holder(m_code))
        holder->End(m_code);
}

uint16_t MaterialsResource(ShaderCode kind)
{
    constexpr uint16_t kResources[kShaderCodeCount] = {kMaterialShadersResource, kMaterialVulkanShadersResource,
                                                       kMaterialMetalShadersResource};
    return kResources[static_cast<size_t>(kind)];
}

void DropUnusedShaderCode()
{
    for (const std::unique_ptr<MaterialCode>& code : TheLibrary().materialCode)
    {
        if (code)
            code->DropUnused();
    }
}

void OpenMaterials(ShaderCode kind)
{
    TheLibrary().OpenMaterials(kind);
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
        if (program.stage == Stage::Pixel && !program.name.starts_with("model") && !program.isForRays)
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
