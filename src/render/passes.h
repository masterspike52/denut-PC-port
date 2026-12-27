#pragma once

#include <cstdint>

#include "render/backend.h"

namespace render
{
// A draw of one triangle over that part of a target, with every state off. It waits for its pipeline.
DrawCall MakePass(const Rect& area);

// Makes the data b0 of both the draw's stages.
void SetPassConstants(Backend& backend, const void* data, uint32_t size, DrawCall* draw);
} // namespace render
