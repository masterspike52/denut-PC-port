#include <algorithm>
#include <cstring>
#include <string_view>
#include <unordered_map>

#include "render/shader_bindings.h"
#include "render/shader_names.h"
#include "render/vulkan_bindings.h"
#include "render/vulkan_shader.h"

// For the systems that only have Vulkan. The registers are found from the bindings that cmake/shaders.cmake gave them.
namespace render
{
namespace
{
// Of SPIR-V's specification.
constexpr size_t kHeaderWords = 5;
constexpr uint32_t kOpName = 5;
constexpr uint32_t kOpEntryPoint = 15;
constexpr uint32_t kOpTypeInt = 21;
constexpr uint32_t kOpTypeImage = 25;
constexpr uint32_t kOpTypePointer = 32;
constexpr uint32_t kOpConstant = 43;
constexpr uint32_t kOpVariable = 59;
constexpr uint32_t kOpAccessChain = 65;
constexpr uint32_t kOpInBoundsAccessChain = 66;
constexpr uint32_t kOpDecorate = 71;
constexpr uint32_t kVertexModel = 0;
constexpr uint32_t kDecorationBinding = 33;
constexpr uint32_t kDecorationSet = 34;
constexpr uint32_t kDimension1d = 0;
constexpr uint32_t kDimension3d = 2;
constexpr uint32_t kDimensionCube = 3;

// What an id stands for, as far as it says so before the functions.
struct Thing
{
    std::string_view name;
    uint32_t binding = UINT32_MAX;
    uint32_t set = UINT32_MAX;
    uint32_t operation = 0;
    uint32_t words[6] = {}; // its operands
};

class Module
{
public:
    explicit Module(std::span<const uint8_t> code) : m_words(code.size() / sizeof(uint32_t))
    {
        std::memcpy(m_words.data(), code.data(), m_words.size() * sizeof(uint32_t));
        for (size_t at = kHeaderWords; at < m_words.size();)
        {
            const uint32_t length = m_words[at] >> 16;
            if (!length || at + length > m_words.size())
                break;
            Read(m_words[at] & 0xFFFF, &m_words[at + 1], length - 1);
            at += length;
        }
    }

    void Describe(ShaderBindings* out)
    {
        const bool vertex = m_model == kVertexModel;
        out->floatConstants = m_constants;
        for (const auto& [id, thing] : m_things)
        {
            if (thing.operation == kOpVariable && thing.set != UINT32_MAX && thing.binding != UINT32_MAX)
                AddResource(thing, vertex, out);
            out->pointSize |= thing.name == "out.var.POINTSIZE";
        }
        const auto bySlot = [](const auto& a, const auto& b) { return a.slot < b.slot; };
        std::ranges::sort(out->samplers, bySlot);
        std::ranges::sort(out->textures, bySlot);
        std::ranges::sort(out->streams, bySlot);
        std::ranges::sort(out->elements, bySlot);
        std::ranges::sort(out->memory, bySlot);
    }

    bool IsVertex() const { return m_model == kVertexModel; }

private:
    void Read(uint32_t operation, const uint32_t* operands, uint32_t count)
    {
        switch (operation)
        {
        case kOpEntryPoint:
            m_model = operands[0];
            break;
        case kOpName:
        {
            const auto* const name = reinterpret_cast<const char*>(operands + 1);
            m_things[operands[0]].name = {name, strnlen(name, (count - 1) * sizeof(uint32_t))};
            break;
        }
        case kOpDecorate:
            if (count > 2 && operands[1] == kDecorationBinding)
                m_things[operands[0]].binding = operands[2];
            else if (count > 2 && operands[1] == kDecorationSet)
                m_things[operands[0]].set = operands[2];
            break;
        case kOpTypeInt:
        case kOpTypeImage:
        case kOpTypePointer:
            Keep(operands[0], operation, operands + 1, count - 1);
            break;
        case kOpConstant:
        case kOpVariable:
            Keep(operands[1], operation, operands, count);
            break;
        case kOpAccessChain:
        case kOpInBoundsAccessChain:
            if (count > 4)
                CountConstants(operands[2], operands[3], operands[4]);
            break;
        default:
            break;
        }
    }

    void Keep(uint32_t id, uint32_t operation, const uint32_t* operands, uint32_t count)
    {
        Thing& thing = m_things[id];
        thing.operation = operation;
        std::copy_n(operands, std::min<size_t>(count, std::size(thing.words)), thing.words);
    }

    uint32_t ValueOf(uint32_t constant) { return m_things[constant].words[2]; }

    // The game's constants are an array, which is all there is in b0. An index that isn't a constant can be any.
    void CountConstants(uint32_t variable, uint32_t member, uint32_t index)
    {
        const Thing& buffer = m_things[variable];
        const uint32_t first = m_model == kVertexModel ? vulkan::kVertexConstants : vulkan::kPixelConstants;
        if (buffer.set != vulkan::kBufferSet || buffer.binding != first || ValueOf(member) != 0)
            return;
        const Thing& known = m_things[index];
        m_constants = std::max(m_constants, known.operation == kOpConstant ? ValueOf(index) + 1 : kMostConstants);
    }

    ViewKind ViewOf(const Thing& variable)
    {
        const Thing& image = m_things[m_things[variable.words[0]].words[1]];
        const uint32_t sampledType = image.words[0];
        const bool isArray = image.words[3] != 0;
        const bool isMultisample = image.words[4] != 0;
        if (isMultisample)
            return m_things[sampledType].operation == kOpTypeInt ? ViewKind::StencilMultisample : ViewKind::Multisample;
        switch (image.words[1])
        {
        case kDimension1d:
            return ViewKind::Line;
        case kDimension3d:
            return ViewKind::Volume;
        case kDimensionCube:
            return ViewKind::Cube;
        default:
            return isArray ? ViewKind::Array : ViewKind::Flat;
        }
    }

    void AddResource(const Thing& thing, bool vertex, ShaderBindings* out)
    {
        const uint32_t binding = thing.binding;
        if (thing.set == vulkan::kBufferSet)
        {
            if (vertex && binding >= vulkan::kModelVertices)
                AddBuffer(thing.name, binding, out);
            return;
        }
        const bool isShared = thing.set == vulkan::kPixelSharedSet;
        const uint32_t firstSampler = thing.set == vulkan::kVertexSet ? vulkan::kVertexSamplers
                                      : isShared                      ? vulkan::kSharedSamplers
                                                                      : vulkan::kPixelSamplers;
        const uint32_t base = isShared ? kFirstSharedSlot : 0;
        if (binding >= firstSampler)
            out->samplers.push_back(SamplerOf(thing.name, static_cast<uint8_t>(base + binding - firstSampler)));
        else
            out->textures.push_back(TextureOf(static_cast<uint8_t>(base + binding), ViewOf(thing)));
    }

    static void AddBuffer(std::string_view name, uint32_t binding, ShaderBindings* out)
    {
        if (binding >= vulkan::kMemory)
            out->memory.push_back(MemoryOf(name, kFirstMemorySlot + binding - vulkan::kMemory));
        else if (binding >= vulkan::kElements)
            AddRawView(name, vulkan::kFirstElementSlot + binding - vulkan::kElements, out);
        else if (binding >= vulkan::kStreams)
            AddRawView(name, kFirstRawSlot + binding - vulkan::kStreams, out);
        else
            AddRawView(name, kModelVertexSlot + binding - vulkan::kModelVertices, out);
    }

    static constexpr uint32_t kMostConstants = 256;

    std::vector<uint32_t> m_words;
    std::unordered_map<uint32_t, Thing> m_things; // by id
    uint32_t m_model = kVertexModel;
    uint32_t m_constants = 0;
};
} // namespace

const ShaderCode kDescribedCode = ShaderCode::Spirv;

bool ReadShaderBindings(std::span<const uint8_t> code, ShaderBindings* out)
{
    if (code.size() <= kHeaderWords * sizeof(uint32_t))
        return false;
    Module module(code);
    module.Describe(out);
    const vulkan::ShaderInterface declares = vulkan::ReadShaderInterface(code);
    if (!module.IsVertex())
    {
        out->targets = declares.outputs;
        return true;
    }
    for (const vulkan::ShaderInterface::Input& declared : declares.inputs)
    {
        VertexInput input{declared.semantic, declared.index, 0};
        if (declared.semantic == kTessellatorSemantic)
            out->tessellated = true;
        else if (FindUsage(declared.semantic, &input.usage))
            out->inputs.push_back(std::move(input));
    }
    return true;
}
} // namespace render
