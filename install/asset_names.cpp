#include "install/asset_names.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <iterator>

#include "core/asset_id.h"
#include "install/big_endian.h"
#include "install/source_file.h"

namespace install
{
namespace
{
constexpr std::string_view kPrefix = "aid_";
constexpr uint32_t kHashMask = 0x00FFFFFF;

// Types whose assets are often named after a model or a bundle.
constexpr const char* kNamedAlike[] = {
    "havok",     "streambundle", "script",  "marker",    "challenge",  "pathenginepreprocess",
    "objparams", "callout",      "animtable", "statetable", "avatarhavokdata",
};

bool IsNameChar(uint8_t c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

uint32_t IdOf(std::string_view type, std::string_view name)
{
    return AssetId_FromName(std::string(kPrefix).append(type).append("_").append(name).c_str(), '\0');
}

// A texture is stored in two parts, "<name>_0x<hash>top" and "<name>_0x<hash>mip", and models name only one of them.
std::string OtherTexturePart(std::string_view name)
{
    constexpr size_t kEndBytes = std::string_view("_0x00000000top").size();
    if (name.size() <= kEndBytes || name.substr(name.size() - kEndBytes, 3) != "_0x")
        return {};
    const std::string base(name.substr(0, name.size() - 3));
    if (name.ends_with("top"))
        return base + "mip";
    return name.ends_with("mip") ? base + "top" : std::string();
}

// The next word of a line, which is cut off it.
std::string_view NextWord(std::string_view* line)
{
    line->remove_prefix(std::min(line->find_first_not_of(' '), line->size()));
    const std::string_view word = line->substr(0, line->find(' '));
    line->remove_prefix(word.size());
    return word;
}
} // namespace

AssetNames::AssetNames()
{
    AddList();
}

void AssetNames::AddList()
{
    std::string_view types;
    for (size_t i = 0; i < kAssetNameListSize; ++i)
    {
        std::string_view line = kAssetNameList[i];
        if (line.starts_with('['))
        {
            types = line.substr(1, line.size() - 2);
            continue;
        }
        std::string_view prefix = NextWord(&line);
        prefix.remove_suffix(1); // the ':'
        const auto add = [&](const std::string& ending) {
            for (std::string_view left = types; !left.empty();)
                Add(NextWord(&left), std::string(prefix) + ending);
        };
        for (std::string_view ending = NextWord(&line); !ending.empty(); ending = NextWord(&line))
        {
            const size_t range = ending.find('<');
            if (range == std::string_view::npos)
            {
                add(std::string(ending));
                continue;
            }
            uint32_t first = 0;
            uint32_t last = 0;
            const char* const end = ending.data() + ending.size();
            const auto number = std::from_chars(ending.data() + range + 1, end, first);
            std::from_chars(number.ptr + 1, end, last);
            for (uint32_t n = first; n <= last; ++n)
                add(std::string(ending.substr(0, range)) + std::to_string(n));
        }
    }
}

void AssetNames::Add(std::string_view type, std::string_view name)
{
    const std::string typeName(type);
    if (name.empty() || AssetType_FromName(typeName.c_str()) == AssetType_Count)
        return;
    const uint32_t id = IdOf(type, name);
    AddId(id, name);
    if (type == "model" || type == "bundle")
    {
        for (const char* const other : kNamedAlike)
            AddId((id & kHashMask) | AssetType_FromName(other) << 24, name);
    }
    if (type == "texture")
    {
        if (const std::string other = OtherTexturePart(name); !other.empty())
            AddId(IdOf(type, other), other);
    }
}

void AssetNames::AddId(uint32_t id, std::string_view name)
{
    std::lock_guard guard(lock);
    names.try_emplace(id, name);
}

void AssetNames::ReadText(std::span<const uint8_t> data)
{
    const std::string_view text(reinterpret_cast<const char*>(data.data()), data.size());
    for (size_t at = text.find(kPrefix); at != std::string_view::npos; at = text.find(kPrefix, at))
    {
        const size_t start = at + kPrefix.size();
        at = start;
        while (at < text.size() && IsNameChar(static_cast<uint8_t>(text[at])))
            ++at;
        const std::string_view name = text.substr(start, at - start);
        const size_t type = name.find('_');
        if (type != std::string_view::npos)
            Add(name.substr(0, type), name.substr(type + 1));
    }
}

void AssetNames::ReadAsset(const SourceAsset& asset)
{
    const uint32_t type = AssetId_GetType(asset.Id());
    if (type == AssetType_FromName("model"))
    {
        ReadText(asset.Part(".data"));   // its textures
        ReadText(asset.Part(".stream")); // itself
    }
    else if (type == AssetType_FromName("xwavebank"))
    {
        // A wave bank is named after what XACT calls it, 8 bytes into its first segment (converters/xwavebank.cpp).
        constexpr size_t kNameBytes = 64;
        const std::span<const uint8_t> bank = asset.Part(".data");
        if (bank.size() < 16)
            return;
        const uint64_t at = uint64_t{BigU32(&bank[12])} + 8;
        if (at + kNameBytes > bank.size())
            return;
        const auto* const text = reinterpret_cast<const char*>(&bank[at]);
        std::string name(text, strnlen(text, kNameBytes));
        std::transform(name.begin(), name.end(), name.begin(),
                       [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 0x20) : c; });
        for (const std::string_view start : {"banjox_", "banjoxdlc_"})
        {
            const std::string whole = std::string(start) + name;
            if (IdOf("xwavebank", whole) == asset.Id())
                Add("xwavebank", whole);
        }
    }
}

std::string AssetNames::Find(uint32_t id) const
{
    std::lock_guard guard(lock);
    const auto it = names.find(id);
    return it == names.end() ? std::string() : it->second;
}
} // namespace install
