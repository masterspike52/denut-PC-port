#include "render/shader_names.h"

#include <algorithm>
#include <charconv>
#include <iterator>

namespace render
{
namespace
{
constexpr std::string_view kUsageSemantics[] = {"POSITION", "BLENDWEIGHT", "BLENDINDICES", "NORMAL",     "PSIZE",
                                                "TEXCOORD", "TANGENT",     "BINORMAL",     "TESSFACTOR", "POSITIONT",
                                                "COLOR",    "FOG",         "DEPTH",        "SAMPLE"};
constexpr std::string_view kElement = "element_";
constexpr std::string_view kMemory = "memory";
constexpr uint32_t kFirstElementSlot = 96;
constexpr uint32_t kFetches = 32;
} // namespace

uint32_t NumberOf(std::string_view digits)
{
    uint32_t value = 0;
    std::from_chars(digits.data(), digits.data() + digits.size(), value);
    return value;
}

bool FindUsage(std::string_view semantic, uint32_t* usage)
{
    const auto found = std::find(std::begin(kUsageSemantics), std::end(kUsageSemantics), semantic);
    *usage = static_cast<uint32_t>(found - std::begin(kUsageSemantics));
    return found != std::end(kUsageSemantics);
}

SamplerUse SamplerOf(std::string_view name, uint8_t slot)
{
    SamplerUse use{slot, slot};
    for (size_t at = name.find('_'); at != std::string_view::npos; at = name.find('_'))
    {
        name.remove_prefix(at + 1);
        const std::string_view word = name.substr(0, name.find('_'));
        if (word == "point" || word == "linear")
            use.mag = use.min = word == "linear";
        else if (word == "mippoint" || word == "miplinear")
            use.mip = word == "miplinear";
        else if (word == "volumelinear")
            use.volume = 1;
        else if (word.starts_with("aniso"))
            use.anisotropy = static_cast<int8_t>(NumberOf(word.substr(5)));
        else if (word.size() > 1 && word[0] == 't' && word.find_first_not_of("0123456789", 1) == std::string_view::npos)
            use.constant = static_cast<uint8_t>(NumberOf(word.substr(1)));
    }
    return use;
}

TextureUse TextureOf(uint8_t slot, ViewKind view)
{
    return {slot, static_cast<uint8_t>(slot % kFetches), view};
}

void AddRawView(std::string_view name, uint32_t slot, ShaderBindings* out)
{
    if (!name.starts_with(kElement))
    {
        out->streams.push_back({slot, slot - kFirstRawSlot});
        return;
    }
    name.remove_prefix(kElement.size());
    const size_t letters = std::min(name.find_first_of("0123456789"), name.size());
    ElementUse use{slot, slot - kFirstElementSlot, 0, NumberOf(name.substr(letters))};
    if (FindUsage(name.substr(0, letters), &use.usage))
        out->elements.push_back(use);
}

MemoryUse MemoryOf(std::string_view name, uint32_t slot)
{
    return {slot, NumberOf(name.substr(std::min(name.size(), kMemory.size())))};
}
} // namespace render
