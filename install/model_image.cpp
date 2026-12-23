#include "install/model_image.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <utility>

#include "assets/types/model_record.h"
#include "assets/types/shader_record.h"
#include "install/big_endian.h"

namespace install
{
namespace
{
constexpr std::string_view kPartNames[ModelImage::PartCount] = {".data", ".stream", ".gpu"};
constexpr uint32_t kWordBytes = 4;
constexpr uint32_t kChunkBytes = 8;
constexpr uint32_t kGraphChunk = 30;
constexpr uint32_t kGraphResources = 0xFC; // ModelAsset_10_54::resources
constexpr char kTextureName[8] = "texture"; // what a texture's record starts with

// Where RenderResources has the pointers to its shaders, those to their code, and their count.
struct ShaderList
{
    bool isVertex;
    uint32_t objects;
    uint32_t codes;
    uint32_t count;
};
constexpr ShaderList kShaderLists[] = {{false, 0x00, 0x04, 0x08}, {true, 0x0C, 0x10, 0x14}};
} // namespace

std::span<const uint8_t> ModelImage::Region(uint32_t region) const
{
    return region ? std::span<const uint8_t>() : std::span<const uint8_t>(data);
}

bool ModelImage::Pointer(uint32_t region, uint32_t offset, Target* out) const
{
    const auto it = region ? slots.end() : slots.find(offset);
    if (it == slots.end())
        return false;
    *out = {0, it->second};
    return true;
}

uint32_t ModelImage::Word(uint32_t at) const
{
    return at > data.size() || data.size() - at < kWordBytes ? 0 : BigU32(&data[at]);
}

std::string ModelImage::Text(uint32_t at) const
{
    if (at >= data.size())
        return {};
    const auto start = data.begin() + at;
    return {start, std::find(start, data.end(), uint8_t{0})};
}

uint32_t ModelImage::Chunk(uint32_t id) const
{
    const uint32_t chunks = Word(0);
    const uint32_t count = Word(kWordBytes);
    for (uint32_t i = 0; i < count && chunks + i * kChunkBytes < data.size(); ++i)
    {
        if (Word(chunks + i * kChunkBytes) == id)
            return Word(chunks + i * kChunkBytes + kWordBytes);
    }
    return 0;
}

uint32_t ModelImage::Add(std::span<const uint8_t> bytes)
{
    constexpr size_t kMask = assets::kModelPartAlignment - 1;
    data.resize((data.size() + kMask) & ~kMask);
    const auto at = static_cast<uint32_t>(data.size());
    data.insert(data.end(), bytes.begin(), bytes.end());
    return at;
}

uint32_t ModelImage::AddRange(const SourceAsset& asset, const SourceAsset::Place& place)
{
    const uint32_t at = Add(asset.Region(place.region).subspan(place.offset, place.size));
    ranges.push_back({place.region, place.offset, place.size, at});
    return at;
}

bool ModelImage::PlaceOf(Target target, uint32_t* out) const
{
    for (const Range& range : ranges)
    {
        if (range.region == target.region && target.offset >= range.offset && target.offset - range.offset < range.size)
        {
            *out = target.offset - range.offset + range.at;
            return true;
        }
    }
    return false;
}

// Where a place in the model's own parts came from.
bool ModelImage::PlaceInAsset(uint32_t at, Target* out) const
{
    for (size_t i = 0; i < ownRanges; ++i)
    {
        const Range& range = ranges[i];
        if (at >= range.at && at - range.at < range.size)
        {
            *out = {range.region, range.offset + at - range.at};
            return true;
        }
    }
    return false;
}

bool ModelImage::Follow(const SourceAsset& asset, uint32_t at, uint32_t* out) const
{
    Target slot;
    Target target;
    return PlaceInAsset(at, &slot) && asset.Pointer(slot.region, slot.offset, &target) && PlaceOf(target, out);
}

bool ModelImage::Build(const SourceAsset& asset, std::string* why)
{
    const std::vector<SourceAsset::Place> parts = asset.Parts();
    for (const SourceAsset::Place& part : parts)
    {
        if (std::find(std::begin(kPartNames), std::end(kPartNames), part.section) == std::end(kPartNames))
        {
            *why = std::format("a model with a part in {}", part.section);
            return false;
        }
    }
    for (size_t i = 0; i < PartCount; ++i)
    {
        const auto part = std::find_if(parts.begin(), parts.end(),
                                       [i](const auto& place) { return place.section == kPartNames[i]; });
        partAt[i] = part == parts.end() ? Add({}) : AddRange(asset, *part);
        partSize[i] = part == parts.end() ? 0 : part->size;
    }
    ownRanges = ranges.size();
    if (ownRanges != parts.size() || partSize[Data] < kChunkBytes)
    {
        *why = "a model without its parts";
        return false;
    }
    return AddShaders(asset, why) && AddPointers(asset, why);
}

// The shaders' literals and microcode, which the bundle keeps apart from the model.
bool ModelImage::AddShaders(const SourceAsset& asset, std::string* why)
{
    *why = "a model without its shaders";
    uint32_t chunks = 0;
    uint32_t graph = 0;
    uint32_t resources = 0;
    if (!Follow(asset, 0, &chunks))
        return false;
    const uint32_t chunkCount = std::min(Word(kWordBytes), partSize[Data] / kChunkBytes);
    for (uint32_t i = 0; i < chunkCount && !graph; ++i)
    {
        if (Word(chunks + i * kChunkBytes) == kGraphChunk &&
            !Follow(asset, chunks + i * kChunkBytes + kWordBytes, &graph))
            return false;
    }
    if (!graph || !Follow(asset, graph, &graph) || !Follow(asset, graph + kGraphResources, &resources))
        return false;

    std::map<std::vector<uint8_t>, size_t> known;
    for (const ShaderList& list : kShaderLists)
    {
        const uint32_t count = Word(resources + list.count);
        if (!count)
            continue;
        uint32_t objects = 0;
        uint32_t codes = 0;
        if (count > partSize[Data] / kWordBytes || !Follow(asset, resources + list.objects, &objects) ||
            !Follow(asset, resources + list.codes, &codes))
            return false;
        for (uint32_t i = 0; i < count; ++i)
        {
            // An object's entry is the address of a pointer to it.
            uint32_t object = 0;
            Target slot;
            Target source;
            if (!Follow(asset, objects + i * kWordBytes, &object) || !Follow(asset, object, &object) ||
                !PlaceInAsset(codes + i * kWordBytes, &slot) || !asset.Pointer(slot.region, slot.offset, &source))
                return false;
            const uint32_t at = object + (list.isVertex ? assets::kVertexShaderBytes : assets::kPixelShaderBytes);
            if (at > data.size() || data.size() - at < assets::kShaderHeaderBytes)
                return false;
            if (std::any_of(data.begin() + object, data.begin() + at, [](uint8_t byte) { return byte != 0; }))
            {
                *why = "a model with a shader object that isn't empty";
                return false;
            }
            if (((Word(at) & assets::kShaderIsVertex) != 0) != list.isVertex)
            {
                *why = "a model with a shader of the other kind";
                return false;
            }
            const uint32_t headerBytes = Word(at + 0x04);
            const uint32_t codeBytes = Word(at + 0x08);
            const auto section = asset.Region(source.region);
            if (headerBytes > data.size() - at || source.offset > section.size() ||
                codeBytes > section.size() - source.offset)
            {
                *why = "a model with a cut short shader";
                return false;
            }
            const auto header = data.begin() + at;
            const auto code = section.subspan(source.offset, codeBytes);
            std::vector<uint8_t> key(header, header + headerBytes);
            key.insert(key.end(), code.begin(), code.end());
            const auto [it, isNew] = known.try_emplace(std::move(key), shaders.size());
            if (isNew)
            {
                shaders.push_back({list.isVertex, {header, header + headerBytes}, {code.begin(), code.end()}, 0, {}});
                shaders.back().at = Add(code);
            }
            Shader& shader = shaders[it->second];
            shader.objects.push_back(at);
            codeAt[codes + i * kWordBytes] = shader.at;
        }
    }
    why->clear();
    return true;
}

// The pointers that leave the model lead to its shaders' code, to its textures, and to texts the bundle shares.
bool ModelImage::AddPointers(const SourceAsset& asset, std::string* why)
{
    std::vector<std::pair<uint32_t, Target>> texts;
    for (size_t i = 0; i < ownRanges; ++i)
    {
        const Range range = ranges[i]; // a copy, as textures are added
        for (const uint32_t offset : asset.Pointers({{}, range.region, range.offset, range.size}))
        {
            const uint32_t slot = offset - range.offset + range.at;
            Target target;
            uint32_t place = 0;
            asset.Pointer(range.region, offset, &target);
            const auto code = codeAt.find(slot);
            const auto section = asset.Region(target.region);
            if (PlaceOf(target, &place))
            {
                slots[slot] = place;
            }
            else if (code != codeAt.end())
            {
                slots[slot] = code->second;
            }
            else if (target.offset < section.size() && section.size() - target.offset >= sizeof(kTextureName) &&
                     std::memcmp(&section[target.offset], kTextureName, sizeof(kTextureName)) == 0)
            {
                if (!AddTexture(asset, target, &place, why))
                    return false;
                slots[slot] = place;
            }
            else
            {
                texts.push_back({slot, target});
            }
        }
    }
    Add({});
    recordSize = static_cast<uint32_t>(data.size());

    std::map<std::pair<uint32_t, uint32_t>, uint32_t> known;
    for (const auto& [slot, target] : texts)
    {
        const auto [it, isNew] = known.try_emplace({target.region, target.offset}, static_cast<uint32_t>(data.size()));
        if (isNew)
        {
            const auto section = asset.Region(target.region);
            const auto start = section.begin() + std::min<size_t>(target.offset, section.size());
            const auto end = std::find(start, section.end(), uint8_t{0});
            if (end == section.end())
            {
                *why = "a model with a pointer that leads to no text";
                return false;
            }
            data.insert(data.end(), start, end + 1);
        }
        slots[slot] = it->second;
    }
    for (const auto& [slot, target] : slots)
    {
        if (slot > data.size() || data.size() - slot < kWordBytes)
        {
            *why = "a model with a pointer past its end";
            return false;
        }
        for (uint32_t i = 0; i < kWordBytes; ++i)
            data[slot + i] = static_cast<uint8_t>(target >> (24 - i * 8));
    }
    return true;
}

// The record's own pointers stay in it. Those to its pixels are ConvertTextureFiles' to follow.
bool ModelImage::AddTexture(const SourceAsset& asset, Target target, uint32_t* at, std::string* why)
{
    SourceAsset::Place place;
    if (!asset.SymbolAt(target, &place) || place.region != target.region || place.offset != target.offset)
    {
        *why = "a model with a texture inside something else";
        return false;
    }
    *at = AddRange(asset, place);
    textures.push_back({*at, place.size, target});
    for (const uint32_t offset : asset.Pointers(place))
    {
        Target inner;
        asset.Pointer(place.region, offset, &inner);
        if (inner.region == place.region && inner.offset >= place.offset && inner.offset - place.offset < place.size)
            slots[*at + offset - place.offset] = *at + inner.offset - place.offset;
    }
    return true;
}
} // namespace install
