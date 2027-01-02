#include "render/texture_average.h"

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

#include "assets/asset_data.h"
#include "assets/d3d_texture.h"
#include "render/d3dx_texels.h"
#include "render/texture_memory.h"

namespace render
{
namespace
{
constexpr size_t kMostKnown = 1 << 16;
constexpr uint32_t kMostStrips = 16; // of blocks, that are looked at of a texture with one level

// Of its smallest level, which is one itself, or else of some of the only one.
std::optional<TextureAverage> WorkOut(const D3DTexture& texture)
{
    const bool hasMips = texture.levels > 1 && texture.mips;
    const assets::AssetDataUse use(hasMips ? texture.mips : texture.data);
    TextureLevel level;
    uint32_t edge = 0;
    uint32_t bytes = 0;
    if (!use.IsThere() || !DxgiBlock(texture.format, &edge, &bytes) ||
        !GetTextureLevel(texture, 0, hasMips ? texture.levels - 1u : 0, &level))
        return std::nullopt;

    const uint32_t strips = std::min(level.rows, kMostStrips);
    std::vector<uint8_t> texels(size_t{level.width} * edge * kTexelBytes);
    uint64_t sums[4] = {};
    uint64_t count = 0;
    for (uint32_t i = 0; i < strips; ++i)
    {
        const uint32_t row = i * level.rows / strips;
        const uint32_t height = std::min(edge, level.height - row * edge);
        if (!DecodeTexels(texture.format, level.data + size_t{level.rowPitch} * row, level.rowPitch, level.width, height,
                          texels.data()))
            return std::nullopt;
        const size_t texelCount = size_t{level.width} * height;
        for (size_t texel = 0; texel < texelCount; ++texel)
        {
            for (uint32_t c = 0; c < 4; ++c)
                sums[c] += texels[texel * kTexelBytes + c];
        }
        count += texelCount;
    }

    constexpr uint32_t kBlueFirst[4] = {2, 1, 0, 3};
    TextureAverage average;
    for (uint32_t c = 0; c < 4; ++c)
    {
        const uint8_t from = texture.components[c];
        average.value[c] = from < 4 ? static_cast<float>(sums[kBlueFirst[from]]) / (255.0f * static_cast<float>(count))
                                    : static_cast<float>(from - 4);
    }
    return average;
}
} // namespace

TextureAverage TextureAverage_Of(const D3DTexture& texture)
{
    static std::mutex mutex;
    static std::unordered_map<uint32_t, TextureAverage> known; // by revision
    if (!texture.revision || texture.d3dFormat)
        return {};
    {
        const std::lock_guard lock(mutex);
        if (const auto found = known.find(texture.revision); found != known.end())
            return found->second;
    }
    const std::optional<TextureAverage> average = WorkOut(texture);
    if (!average)
        return {};
    const std::lock_guard lock(mutex);
    if (known.size() >= kMostKnown)
        known.clear();
    return known.try_emplace(texture.revision, *average).first->second;
}
} // namespace render
