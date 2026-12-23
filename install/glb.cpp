#include "install/glb.h"

#include <algorithm>
#include <string>

namespace install
{
namespace
{
constexpr uint32_t kMagic = 0x46546C67;     // "glTF"
constexpr uint32_t kChunkJson = 0x4E4F534A; // "JSON"
constexpr uint32_t kChunkBinary = 0x004E4942; // "BIN"
constexpr uint32_t kVersion = 2;
constexpr uint32_t kHeaderBytes = 12;
constexpr uint32_t kChunkHeaderBytes = 8;

void AppendU32(std::vector<uint8_t>* out, uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
        out->push_back(static_cast<uint8_t>(value >> shift));
}

template <typename T>
std::span<const uint8_t> BytesOf(std::span<const T> values)
{
    return {reinterpret_cast<const uint8_t*>(values.data()), values.size_bytes()};
}
} // namespace

uint32_t GlbWriter::AddView(std::span<const uint8_t> bytes, Target target, uint32_t stride)
{
    assets::Json view = assets::Json::Object();
    view.Set("buffer", assets::Json::Unsigned(0));
    view.Set("byteOffset", assets::Json::Unsigned(data.size()));
    view.Set("byteLength", assets::Json::Unsigned(bytes.size()));
    if (stride)
        view.Set("byteStride", assets::Json::Unsigned(stride));
    if (target != Target::None)
        view.Set("target", assets::Json::Unsigned(static_cast<uint32_t>(target)));
    data.insert(data.end(), bytes.begin(), bytes.end());
    data.resize((data.size() + 3) & ~size_t{3});
    views.Add(std::move(view));
    return static_cast<uint32_t>(views.Count() - 1);
}

assets::Json GlbWriter::Accessor(uint32_t view, uint32_t componentType, size_t count, uint32_t width) const
{
    assets::Json accessor = assets::Json::Object();
    accessor.Set("bufferView", assets::Json::Unsigned(view));
    accessor.Set("componentType", assets::Json::Unsigned(componentType));
    accessor.Set("count", assets::Json::Unsigned(count / width));
    accessor.Set("type", assets::Json::String(width == 1    ? "SCALAR"
                                              : width == 2  ? "VEC2"
                                              : width == 3  ? "VEC3"
                                              : width == 16 ? "MAT4"
                                                            : "VEC4"));
    return accessor;
}

uint32_t GlbWriter::Add(std::span<const float> values, uint32_t width, Target target)
{
    accessors.Add(Accessor(AddView(BytesOf(values), target), kGltfF32, values.size(), width));
    return static_cast<uint32_t>(accessors.Count() - 1);
}

uint32_t GlbWriter::Add(std::span<const uint16_t> values, uint32_t width, Target target)
{
    accessors.Add(Accessor(AddView(BytesOf(values), target), kGltfU16, values.size(), width));
    return static_cast<uint32_t>(accessors.Count() - 1);
}

uint32_t GlbWriter::AddBounded(std::span<const float> values, uint32_t width, Target target)
{
    assets::Json accessor = Accessor(AddView(BytesOf(values), target), kGltfF32, values.size(), width);
    SetBounds(&accessor, values, width);
    accessors.Add(std::move(accessor));
    return static_cast<uint32_t>(accessors.Count() - 1);
}

uint32_t GlbWriter::AddValues(const Values& values, std::span<const float> bounds)
{
    assets::Json accessor = Accessor(values.view, values.componentType, values.count * values.width, values.width);
    accessor.Set("byteOffset", assets::Json::Unsigned(values.offset));
    if (values.normalized)
        accessor.Set("normalized", assets::Json::Bool(true));
    if (!bounds.empty())
        SetBounds(&accessor, bounds, values.width);
    accessors.Add(std::move(accessor));
    return static_cast<uint32_t>(accessors.Count() - 1);
}

void GlbWriter::SetBounds(assets::Json* accessor, std::span<const float> values, uint32_t width)
{
    assets::Json low = assets::Json::Array();
    assets::Json high = assets::Json::Array();
    for (size_t i = 0; i < width && i < values.size(); ++i)
    {
        float least = values[i];
        float most = values[i];
        for (size_t j = i; j < values.size(); j += width)
        {
            least = std::min(least, values[j]);
            most = std::max(most, values[j]);
        }
        low.Add(assets::Json::Float(least));
        high.Add(assets::Json::Float(most));
    }
    accessor->Set("min", std::move(low));
    accessor->Set("max", std::move(high));
}

std::vector<uint8_t> GlbWriter::Finish(assets::Json document)
{
    if (accessors.Count()) // glTF has no empty lists
        document.Set("accessors", std::move(accessors));
    if (views.Count())
        document.Set("bufferViews", std::move(views));
    if (!data.empty())
    {
        assets::Json buffer = assets::Json::Object();
        buffer.Set("byteLength", assets::Json::Unsigned(data.size()));
        document.Set("buffers", assets::Json::Array()).Add(std::move(buffer));
    }

    std::string text = document.Dump();
    text.resize((text.size() + 3) & ~size_t{3}, ' ');
    std::vector<uint8_t> file;
    const size_t bytes = kHeaderBytes + kChunkHeaderBytes + text.size() + kChunkHeaderBytes + data.size();
    file.reserve(bytes);
    AppendU32(&file, kMagic);
    AppendU32(&file, kVersion);
    AppendU32(&file, static_cast<uint32_t>(bytes));
    AppendU32(&file, static_cast<uint32_t>(text.size()));
    AppendU32(&file, kChunkJson);
    file.insert(file.end(), text.begin(), text.end());
    AppendU32(&file, static_cast<uint32_t>(data.size()));
    AppendU32(&file, kChunkBinary);
    file.insert(file.end(), data.begin(), data.end());
    return file;
}
} // namespace install
