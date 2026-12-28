#include <spirv_cross/spirv_cross_c.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "render/material.h"
#include "render/metal_shader.h"
#include "render/vulkan_bindings.h"
#include "render/vulkan_shader.h"

// Turns shaders that were compiled for Vulkan into Metal's, while the game is built:
//   denut_metal shader|materials <the SPIR-V, or what denut_materials wrote> <what to write> <Metal's compiler and options>
namespace
{
using Bytes = std::vector<uint8_t>;

constexpr uint32_t kLanguageVersion = SPVC_MAKE_MSL_VERSION(3, 0, 0);

// Where in Metal a binding of one of Vulkan's sets is, see vulkan_bindings.h.
uint32_t BufferOf(uint32_t binding)
{
    using namespace render;
    if (binding <= vulkan::kPictureConstants)
        return binding;
    if (binding >= vulkan::kMemory)
        return metal::kMemory + binding - vulkan::kMemory;
    if (binding >= vulkan::kElements)
        return metal::kElements + binding - vulkan::kElements;
    if (binding >= vulkan::kStreams)
        return metal::kStreams + binding - vulkan::kStreams;
    if (binding >= vulkan::kModelVertices)
        return binding == vulkan::kModelVertices ? metal::kModelVertices : metal::kModelBones;
    return binding - vulkan::kPixelConstants;
}

uint32_t TextureOf(uint32_t set, uint32_t binding)
{
    return set == render::vulkan::kPixelSharedSet ? render::kFirstSharedSlot + binding : binding;
}

uint32_t SamplerOf(uint32_t set, uint32_t binding)
{
    using namespace render;
    if (set == vulkan::kPixelSharedSet)
        return kFirstSharedSlot + binding - vulkan::kSharedSamplers;
    return binding - (set == vulkan::kVertexSet ? vulkan::kVertexSamplers : vulkan::kPixelSamplers);
}

// One shader's translation, with all that SPIRV-Cross keeps for it.
class Translation
{
public:
    Translation() { spvc_context_create(&m_context); }
    ~Translation() { spvc_context_destroy(m_context); }
    Translation(const Translation&) = delete;
    Translation& operator=(const Translation&) = delete;

    bool Run(std::span<const uint8_t> code, std::string* text, render::metal::ShaderHeader* header)
    {
        m_words.resize(code.size() / sizeof(uint32_t));
        std::memcpy(m_words.data(), code.data(), m_words.size() * sizeof(uint32_t));
        spvc_parsed_ir parsed = nullptr;
        if (spvc_context_parse_spirv(m_context, m_words.data(), m_words.size(), &parsed) != SPVC_SUCCESS ||
            spvc_context_create_compiler(m_context, SPVC_BACKEND_MSL, parsed, SPVC_CAPTURE_MODE_TAKE_OWNERSHIP,
                                         &m_compiler) != SPVC_SUCCESS)
            return false;
        m_stage = spvc_compiler_get_execution_model(m_compiler);
        const char* const entry = render::vulkan::EntryPointOf(code);
        if (spvc_compiler_rename_entry_point(m_compiler, entry, render::metal::kFunctionName, m_stage) != SPVC_SUCCESS)
            return false;
        MakePositionInvariant();
        if (!SetOptions() || !Describe(code, header))
            return false;
        const char* source = nullptr;
        if (spvc_compiler_compile(m_compiler, &source) != SPVC_SUCCESS)
            return false;
        *text = source;
        return true;
    }

    std::string Problem() const { return spvc_context_get_last_error_string(m_context); }

private:
    // The same place has to come out the same in every shader. Metal promises that for the position as a whole, while
    // SPIRV-Cross would have each precise step of it done by a function that isn't optimized.
    void MakePositionInvariant()
    {
        constexpr size_t kHeaderWords = 5;
        constexpr uint32_t kOpDecorate = 71;
        for (size_t at = kHeaderWords; at < m_words.size() && m_words[at] >> 16; at += m_words[at] >> 16)
        {
            if ((m_words[at] & 0xFFFF) != kOpDecorate || at + 2 >= m_words.size())
                continue;
            const uint32_t id = m_words[at + 1];
            if (m_words[at + 2] == SpvDecorationNoContraction)
                spvc_compiler_unset_decoration(m_compiler, id, SpvDecorationNoContraction);
            else if (m_words[at + 2] == SpvDecorationBuiltIn && m_words[at + 3] == SpvBuiltInPosition)
                spvc_compiler_set_decoration(m_compiler, id, SpvDecorationInvariant, 1);
        }
    }

    bool SetOptions()
    {
        spvc_compiler_options options = nullptr;
        if (spvc_compiler_create_compiler_options(m_compiler, &options) != SPVC_SUCCESS)
            return false;
        spvc_compiler_options_set_uint(options, SPVC_COMPILER_OPTION_MSL_VERSION, kLanguageVersion);
        spvc_compiler_options_set_uint(options, SPVC_COMPILER_OPTION_MSL_PLATFORM, SPVC_MSL_PLATFORM_MACOS);
        spvc_compiler_options_set_bool(options, SPVC_COMPILER_OPTION_MSL_ENABLE_CLIP_DISTANCE_USER_VARYING, SPVC_FALSE);
        // A pipeline can't be made when a target has more components than the shader gives it.
        spvc_compiler_options_set_bool(options, SPVC_COMPILER_OPTION_MSL_PAD_FRAGMENT_OUTPUT_COMPONENTS, SPVC_TRUE);
        return spvc_compiler_install_compiler_options(m_compiler, options) == SPVC_SUCCESS;
    }

    // Gives each of the kind its place, which take also notes down.
    template <typename Take>
    bool Bind(spvc_resource_type type, Take take)
    {
        const spvc_reflected_resource* list = nullptr;
        size_t count = 0;
        if (spvc_resources_get_resource_list_for_type(m_resources, type, &list, &count) != SPVC_SUCCESS)
            return false;
        for (size_t i = 0; i < count; ++i)
        {
            spvc_msl_resource_binding_2 place;
            spvc_msl_resource_binding_init_2(&place);
            place.stage = m_stage;
            place.desc_set = spvc_compiler_get_decoration(m_compiler, list[i].id, SpvDecorationDescriptorSet);
            place.binding = spvc_compiler_get_decoration(m_compiler, list[i].id, SpvDecorationBinding);
            place.count = 1;
            if (!take(list[i], &place) ||
                spvc_compiler_msl_add_resource_binding_2(m_compiler, &place) != SPVC_SUCCESS)
                return false;
        }
        return true;
    }

    render::ViewKind ViewOf(const spvc_reflected_resource& texture) const
    {
        using render::ViewKind;
        const spvc_type type = spvc_compiler_get_type_handle(m_compiler, texture.type_id);
        const spvc_type sampled = spvc_compiler_get_type_handle(m_compiler, spvc_type_get_image_sampled_type(type));
        const bool isStencil = spvc_type_get_basetype(sampled) == SPVC_BASETYPE_UINT32;
        if (spvc_type_get_image_multisampled(type))
            return isStencil ? ViewKind::StencilMultisample : ViewKind::Multisample;
        if (isStencil)
            return ViewKind::Stencil;
        switch (spvc_type_get_image_dimension(type))
        {
        case SpvDim1D:
            return ViewKind::Line;
        case SpvDim3D:
            return ViewKind::Volume;
        case SpvDimCube:
            return ViewKind::Cube;
        default:
            return spvc_type_get_image_arrayed(type) ? ViewKind::Array : ViewKind::Flat;
        }
    }

    bool Describe(std::span<const uint8_t> code, render::metal::ShaderHeader* header)
    {
        using namespace render;
        spvc_set used = nullptr;
        if (spvc_compiler_get_active_interface_variables(m_compiler, &used) != SPVC_SUCCESS ||
            spvc_compiler_create_shader_resources_for_active_variables(m_compiler, &m_resources, used) != SPVC_SUCCESS)
            return false;
        *header = {};
        header->magic = metal::kShaderMagic;
        const auto takeBuffer = [&](const spvc_reflected_resource&, spvc_msl_resource_binding_2* place)
        {
            place->msl_buffer = BufferOf(place->binding);
            header->buffers |= 1u << place->msl_buffer;
            return place->desc_set == vulkan::kBufferSet && place->msl_buffer < metal::kBufferCount;
        };
        const auto takeTexture = [&](const spvc_reflected_resource& texture, spvc_msl_resource_binding_2* place)
        {
            place->msl_texture = TextureOf(place->desc_set, place->binding);
            if (place->msl_texture >= kMaxTextureSlot)
                return false;
            header->textures |= 1ull << place->msl_texture;
            header->views[place->msl_texture] = ViewOf(texture);
            return true;
        };
        const auto takeSampler = [&](const spvc_reflected_resource&, spvc_msl_resource_binding_2* place)
        {
            place->msl_sampler = SamplerOf(place->desc_set, place->binding);
            header->samplers |= 1u << place->msl_sampler;
            return place->msl_sampler < kMaxSamplerSlot;
        };
        if (!Bind(SPVC_RESOURCE_TYPE_UNIFORM_BUFFER, takeBuffer) || !Bind(SPVC_RESOURCE_TYPE_STORAGE_BUFFER, takeBuffer) ||
            !Bind(SPVC_RESOURCE_TYPE_SEPARATE_IMAGE, takeTexture) ||
            !Bind(SPVC_RESOURCE_TYPE_SEPARATE_SAMPLERS, takeSampler))
            return false;

        const spvc_specialization_constant* constants = nullptr;
        size_t constantCount = 0;
        spvc_compiler_get_specialization_constants(m_compiler, &constants, &constantCount);
        header->hasSamplesConstant = constantCount != 0;
        const vulkan::ShaderInterface declares = vulkan::ReadShaderInterface(code);
        if (m_stage != SpvExecutionModelVertex)
        {
            header->outputs = declares.outputs;
            header->doesMoreThanColor = vulkan::DoesMoreThanColor(code);
            return true;
        }
        if (declares.inputs.size() > metal::kMostInputs)
            return false;
        for (const vulkan::ShaderInterface::Input& input : declares.inputs)
        {
            metal::ShaderInput& to = header->inputs[header->inputCount++];
            if (input.semantic.size() >= sizeof(to.semantic))
                return false;
            input.semantic.copy(to.semantic, sizeof(to.semantic) - 1);
            to.index = input.index;
            to.location = input.location;
            to.type = TypeOfInput(input.location);
        }
        return true;
    }

    render::metal::InputType TypeOfInput(uint32_t location) const
    {
        using render::metal::InputType;
        const spvc_reflected_resource* list = nullptr;
        size_t count = 0;
        spvc_resources_get_resource_list_for_type(m_resources, SPVC_RESOURCE_TYPE_STAGE_INPUT, &list, &count);
        for (size_t i = 0; i < count; ++i)
        {
            if (spvc_compiler_get_decoration(m_compiler, list[i].id, SpvDecorationLocation) != location)
                continue;
            const spvc_basetype type =
                spvc_type_get_basetype(spvc_compiler_get_type_handle(m_compiler, list[i].base_type_id));
            return type == SPVC_BASETYPE_UINT32  ? InputType::Uint
                   : type == SPVC_BASETYPE_INT32 ? InputType::Int
                                                 : InputType::Float;
        }
        return InputType::Float;
    }

    spvc_context m_context = nullptr;
    spvc_compiler m_compiler = nullptr;
    spvc_resources m_resources = nullptr;
    SpvExecutionModel m_stage = SpvExecutionModelVertex;
    std::vector<uint32_t> m_words;
};

bool Fail(const std::string& why)
{
    std::fprintf(stderr, "denut_metal: error: %s\n", why.c_str());
    return false;
}

bool ReadFile(const std::filesystem::path& path, Bytes* out)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        return Fail("can't read " + path.string());
    out->resize(static_cast<size_t>(file.tellg()));
    file.seekg(0);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(out->data()), static_cast<std::streamsize>(out->size())));
}

bool WriteFile(const std::filesystem::path& path, std::span<const uint8_t> bytes)
{
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    file.close();
    return file || Fail("can't write " + path.string());
}

std::string Quoted(const std::string& word)
{
    return "\"" + word + "\"";
}

// name is where the files in between go, without their endings. Those of a shader that fails stay.
bool Make(std::span<const uint8_t> code, const std::filesystem::path& name, const std::string& compiler, Bytes* out)
{
    Translation translation;
    std::string text;
    render::metal::ShaderHeader header;
    if (!translation.Run(code, &text, &header))
        return Fail(name.string() + ": " + translation.Problem());
    const std::string source = name.string() + ".metal";
    const std::string library = name.string() + ".metallib";
    if (!WriteFile(source, {reinterpret_cast<const uint8_t*>(text.data()), text.size()}))
        return false;
    std::string command = compiler + " -o " + Quoted(library) + " " + Quoted(source);
#ifdef _WIN32
    command = Quoted(command); // cmd takes the first and the last off
#endif
    Bytes compiled;
    if (std::system(command.c_str()) != 0)
        return Fail("Metal's compiler doesn't take " + source);
    if (!ReadFile(library, &compiled))
        return false;
    std::error_code none;
    std::filesystem::remove(source, none);
    std::filesystem::remove(library, none);
    header.librarySize = static_cast<uint32_t>(compiled.size());
    compiled.resize((compiled.size() + 7) / 8 * 8);
    out->resize(sizeof(header) + compiled.size());
    std::memcpy(out->data(), &header, sizeof(header));
    std::memcpy(out->data() + sizeof(header), compiled.data(), compiled.size());
    return true;
}

// The file with all materials' shaders, with each of them turned into Metal's. Many share theirs.
bool MakeMaterials(const Bytes& file, const std::filesystem::path& path, const std::string& compiler, Bytes* out)
{
    render::MaterialShadersHeader header;
    if (file.size() < sizeof(header))
        return Fail("no materials");
    std::memcpy(&header, file.data(), sizeof(header));
    std::vector<render::MaterialShader> table(header.count);
    const size_t start = sizeof(header) + table.size() * sizeof(table[0]);
    if (header.magic != render::kMaterialShadersMagic || file.size() < start)
        return Fail("no materials");
    std::copy(file.begin() + sizeof(header), file.begin() + start, reinterpret_cast<uint8_t*>(table.data()));

    struct Shader
    {
        uint32_t size;
        Bytes made;
        uint32_t offset;
    };
    std::map<uint32_t, Shader> shaders; // by where they were
    for (const render::MaterialShader& shader : table)
    {
        shaders.try_emplace(shader.offset, Shader{shader.size, {}, 0});
        shaders.try_emplace(shader.testedOffset, Shader{shader.testedSize, {}, 0});
    }
    const std::filesystem::path folder = path.string() + ".parts";
    std::filesystem::create_directories(folder);
    std::atomic<bool> isGood{true};
    {
        std::mutex mutex;
        auto next = shaders.begin();
        std::vector<std::thread> threads;
        for (uint32_t i = 0; i < std::max(2u, std::thread::hardware_concurrency()) - 1; ++i)
        {
            threads.emplace_back(
                [&]
                {
                    for (;;)
                    {
                        std::unique_lock lock(mutex);
                        if (next == shaders.end() || !isGood)
                            return;
                        auto& [offset, shader] = *next++;
                        lock.unlock();
                        if (offset > file.size() || shader.size > file.size() - offset ||
                            !Make({&file[offset], shader.size}, folder / std::to_string(offset), compiler, &shader.made))
                            isGood = false;
                    }
                });
        }
        for (std::thread& thread : threads)
            thread.join();
    }
    if (!isGood)
        return false;
    std::error_code none;
    std::filesystem::remove(folder, none);

    out->resize(start);
    for (auto& [offset, shader] : shaders)
    {
        shader.offset = static_cast<uint32_t>(out->size());
        out->insert(out->end(), shader.made.begin(), shader.made.end());
    }
    for (render::MaterialShader& shader : table)
    {
        const Shader& plain = shaders.at(shader.offset);
        const Shader& tested = shaders.at(shader.testedOffset);
        shader = {shader.structure, plain.offset, static_cast<uint32_t>(plain.made.size()), tested.offset,
                  static_cast<uint32_t>(tested.made.size())};
    }
    std::memcpy(out->data(), &header, sizeof(header));
    std::memcpy(out->data() + sizeof(header), table.data(), start - sizeof(header));
    std::printf("%zu materials, %zu shaders, %zu KB\n", table.size(), shaders.size(), out->size() / 1024);
    return true;
}
} // namespace

int main(int count, char** arguments)
{
    if (count < 5)
    {
        Fail("needs shader or materials, the file to read, the file to write and Metal's compiler");
        return 1;
    }
    const bool isMaterials = std::string_view(arguments[1]) == "materials";
    const std::filesystem::path path = arguments[3];
    std::string compiler = Quoted(arguments[4]);
    for (int i = 5; i < count; ++i)
        compiler += std::string(" ") + arguments[i];
    Bytes from;
    Bytes made;
    const bool done = ReadFile(arguments[2], &from) &&
                      (isMaterials ? MakeMaterials(from, path, compiler, &made) : Make(from, path, compiler, &made)) &&
                      WriteFile(path, made);
    return done ? 0 : 1;
}
