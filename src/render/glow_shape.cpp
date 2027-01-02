#include "render/glow_shape.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "assets/asset_data.h"
#include "assets/d3d_buffer.h"
#include "core/half_float.h"

namespace render
{
GlowShape GlowShape_Of(const D3DVertexBuffer& vertices, uint32_t stride, bool isWholeFloats,
                       const D3DIndexBuffer& indices, uint32_t indexCount, uint32_t copies)
{
    using Place = std::array<float, 3>;
    const assets::AssetDataUse vertexUse(vertices.data);
    const assets::AssetDataUse indexUse(indices.data);
    const uint32_t vertexCount = stride ? vertices.size / stride : 0;
    if (!vertexUse.IsThere() || !indexUse.IsThere() || !vertexCount || !copies ||
        (indices.indexSize != 2 && indices.indexSize != 4))
        return {};
    const auto placeOf = [&](uint32_t n)
    {
        uint32_t vertex = 0;
        std::memcpy(&vertex, indices.data + size_t{n} * indices.indexSize, indices.indexSize);
        const uint8_t* const at = vertices.data + size_t{std::min(vertex / copies, vertexCount - 1)} * stride;
        Place place;
        if (isWholeFloats)
        {
            std::memcpy(place.data(), at, sizeof(place));
        }
        else
        {
            uint16_t halves[3];
            std::memcpy(halves, at, sizeof(halves));
            std::transform(std::begin(halves), std::end(halves), place.begin(), FloatOfHalf);
        }
        return place;
    };

    GlowShape shape;
    const uint32_t count = std::min(indexCount, indices.size / indices.indexSize) / 3 * 3;
    for (uint32_t n = 0; n < count; n += 3)
    {
        const Place corners[3] = {placeOf(n), placeOf(n + 1), placeOf(n + 2)};
        float square = 0.0f;
        for (size_t i = 0; i < 3; ++i)
        {
            const size_t j = (i + 1) % 3;
            const size_t k = (i + 2) % 3;
            const float slope = (corners[1][j] - corners[0][j]) * (corners[2][k] - corners[0][k]) -
                                (corners[1][k] - corners[0][k]) * (corners[2][j] - corners[0][j]);
            square += slope * slope;
        }
        const float area = 0.5f * std::sqrt(square);
        shape.area += area;
        for (size_t i = 0; i < 3; ++i)
            shape.middle[i] += area * (corners[0][i] + corners[1][i] + corners[2][i]) / 3.0f;
    }
    if (!(shape.area > 0.0f) || !std::isfinite(shape.area))
        return {};
    for (float& each : shape.middle)
        each /= shape.area;
    for (uint32_t n = 0; n < count; ++n)
    {
        const Place place = placeOf(n);
        shape.radius = std::max(shape.radius, std::hypot(place[0] - shape.middle[0], place[1] - shape.middle[1],
                                                         place[2] - shape.middle[2]));
    }
    return shape;
}
} // namespace render
