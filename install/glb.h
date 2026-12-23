#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "assets/json.h"

namespace install
{
// glTF's component types.
constexpr uint32_t kGltfU8 = 5121;
constexpr uint32_t kGltfU16 = 5123;
constexpr uint32_t kGltfF32 = 5126;

// Gathers the binary part of a .glb file. The caller builds the document around the accessors' indices.
class GlbWriter
{
public:
    enum class Target : uint32_t // what a view is for, by glTF's numbers
    {
        None = 0,
        Vertices = 34962,
        Indices = 34963,
    };

    // Each adds an accessor with a view of its own. The width is a value's components: 1 to 4, or 16 for a matrix.
    uint32_t Add(std::span<const float> values, uint32_t width, Target target = Target::None);
    uint32_t Add(std::span<const uint16_t> values, uint32_t width, Target target = Target::None);
    // With the smallest and largest value of each component, which glTF wants of positions and times.
    uint32_t AddBounded(std::span<const float> values, uint32_t width, Target target = Target::None);

    // Bytes to keep as they are, which start on a word. Values inside them can have accessors too: a view of vertices
    // needs their stride, and the bounds are those of the floats given.
    struct Values
    {
        uint32_t view;
        uint32_t offset;
        uint32_t componentType; // kGltfU8 to kGltfF32
        size_t count;
        uint32_t width;
        bool normalized;
    };
    uint32_t AddView(std::span<const uint8_t> bytes, Target target = Target::None, uint32_t stride = 0);
    uint32_t AddValues(const Values& values, std::span<const float> bounds = {});

    // The whole file: the document with the accessors, views and buffer added to it, then the bytes.
    std::vector<uint8_t> Finish(assets::Json document);

private:
    assets::Json Accessor(uint32_t view, uint32_t componentType, size_t count, uint32_t width) const;
    static void SetBounds(assets::Json* accessor, std::span<const float> values, uint32_t width);

    std::vector<uint8_t> data;
    assets::Json views = assets::Json::Array();
    assets::Json accessors = assets::Json::Array();
};
} // namespace install
