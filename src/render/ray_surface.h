#pragma once

#include <span>

#include "render/ray_instance.h"
#include "render/texture_average.h"

namespace render
{
struct KeptVertexData;
struct MaterialConstants;
struct MaterialData;

// What a ray sees of a model where it hits it: one texture at most for each of the material's colour, glow and opacity.
// Without a material it's grey. The averages are of the material's reads, which stand for those there's no room for.
RaySurface WorkOutRaySurface(const KeptVertexData& vertices, const MaterialData* material,
                             const MaterialConstants* values, std::span<const TextureAverage> averages);
} // namespace render
