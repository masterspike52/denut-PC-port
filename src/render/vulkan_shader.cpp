#include "render/vulkan_shader.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <string_view>
#include <unordered_map>

namespace render::vulkan
{
namespace
{
// Of SPIR-V's specification.
constexpr size_t kHeaderWords = 5;
constexpr uint32_t kOpName = 5;
constexpr uint32_t kOpEntryPoint = 15;
constexpr uint32_t kOpExecutionMode = 16;
constexpr uint32_t kOpFunction = 54;
constexpr uint32_t kOpVariable = 59;
constexpr uint32_t kOpDecorate = 71;
constexpr uint32_t kDiscards[] = {252, 4416, 5380}; // OpKill, OpTerminateInvocation, OpDemoteToHelperInvocation
constexpr uint32_t kModeDepthReplacing = 12;
constexpr uint32_t kBuiltInSampleMask = 20;
constexpr uint32_t kStorageOutput = 3;
constexpr uint32_t kDecorationBuiltIn = 11;
constexpr uint32_t kDecorationLocation = 30;
constexpr uint32_t kDecorationBinding = 33;
constexpr uint32_t kDecorationSet = 34;

constexpr std::string_view kInputPrefix = "in.var."; // which dxc puts before the semantic

struct Decorations
{
    std::string_view name;
    uint32_t location = UINT32_MAX;
    uint32_t binding = UINT32_MAX;
    uint32_t set = UINT32_MAX;
    bool isOutput = false;
};
} // namespace

ShaderInterface ReadShaderInterface(std::span<const uint8_t> code)
{
    std::vector<uint32_t> words(code.size() / sizeof(uint32_t));
    std::memcpy(words.data(), code.data(), words.size() * sizeof(uint32_t));

    std::unordered_map<uint32_t, Decorations> found; // by id
    for (size_t at = kHeaderWords; at < words.size();)
    {
        const uint32_t operation = words[at] & 0xFFFF;
        const size_t length = words[at] >> 16;
        if (!length || at + length > words.size() || operation == kOpFunction)
            break;
        if (operation == kOpName && length > 2)
        {
            const auto* const name = reinterpret_cast<const char*>(&words[at + 2]);
            found[words[at + 1]].name = {name, strnlen(name, (length - 2) * sizeof(uint32_t))};
        }
        else if (operation == kOpDecorate && length > 3)
        {
            Decorations& decorations = found[words[at + 1]];
            const uint32_t value = words[at + 3];
            if (words[at + 2] == kDecorationLocation)
                decorations.location = value;
            else if (words[at + 2] == kDecorationBinding)
                decorations.binding = value;
            else if (words[at + 2] == kDecorationSet)
                decorations.set = value;
        }
        else if (operation == kOpVariable && length > 3)
            found[words[at + 2]].isOutput = words[at + 3] == kStorageOutput;
        at += length;
    }

    ShaderInterface shader;
    for (const auto& [id, decorations] : found)
    {
        if (decorations.set < std::size(shader.bindings) && decorations.binding < 64)
            shader.bindings[decorations.set] |= 1ull << decorations.binding;
        if (decorations.isOutput && decorations.location < 32)
            shader.outputs |= 1u << decorations.location;
        if (decorations.location == UINT32_MAX || !decorations.name.starts_with(kInputPrefix))
            continue;
        const std::string_view name = decorations.name.substr(kInputPrefix.size());
        const size_t end = name.find_last_not_of("0123456789") + 1; // the index comes last, if it has one
        uint32_t index = 0;
        for (const char digit : name.substr(end))
            index = index * 10 + static_cast<uint32_t>(digit - '0');
        shader.inputs.push_back({std::string(name.substr(0, end)), index, decorations.location});
    }
    std::sort(shader.inputs.begin(), shader.inputs.end(), [](const auto& a, const auto& b)
              { return a.location < b.location; });
    return shader;
}

const char* EntryPointOf(std::span<const uint8_t> code)
{
    constexpr size_t kNameWord = 3;
    const auto wordAt = [&](size_t index)
    {
        uint32_t word = 0;
        std::memcpy(&word, &code[index * sizeof(word)], sizeof(word));
        return word;
    };
    for (size_t at = kHeaderWords; (at + kNameWord) * sizeof(uint32_t) < code.size();)
    {
        const uint32_t word = wordAt(at);
        if ((word & 0xFFFF) == kOpEntryPoint)
            return reinterpret_cast<const char*>(&code[(at + kNameWord) * sizeof(uint32_t)]);
        if (!(word >> 16))
            break;
        at += word >> 16;
    }
    return "main";
}

bool DoesMoreThanColor(std::span<const uint8_t> code)
{
    std::vector<uint32_t> words(code.size() / sizeof(uint32_t));
    std::memcpy(words.data(), code.data(), words.size() * sizeof(uint32_t));
    for (size_t at = kHeaderWords; at < words.size();)
    {
        const uint32_t operation = words[at] & 0xFFFF;
        const size_t length = words[at] >> 16;
        if (!length || at + length > words.size())
            return true;
        if (std::find(std::begin(kDiscards), std::end(kDiscards), operation) != std::end(kDiscards))
            return true;
        if (operation == kOpExecutionMode && length > 2 && words[at + 2] == kModeDepthReplacing)
            return true;
        if (operation == kOpDecorate && length > 3 && words[at + 2] == kDecorationBuiltIn &&
            words[at + 3] == kBuiltInSampleMask)
            return true;
        at += length;
    }
    return false;
}
} // namespace render::vulkan
