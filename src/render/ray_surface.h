#pragma once

#include "render/ray_instance.h"

namespace render
{
struct KeptVertexData;
struct MaterialConstants;
struct MaterialData;

// What a ray sees of a model where it hits it: one texture at most for each of the material's colour, glow and opacity.
// Without a material it's grey. What each draw has of its own is left as if there were none of it.
RaySurface WorkOutRaySurface(const KeptVertexData& vertices, const MaterialData* material,
                             const MaterialConstants* values);
} // namespace render
