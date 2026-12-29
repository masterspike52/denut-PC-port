#pragma once

#include <cstdint>

#include "core/math.h"

struct RendererDrawItems;
struct RendererFrameBuffer;
struct WorldRenderer;

// Port-only: the RTX options. Rays need more of the world than the picture shows.

// The render::RayEffects that the options ask for and the card can do. A debug view has only its own.
uint32_t RayTracing_Effects();
// Whether the frame has any of these render::RayEffects, which goes only for a picture with a single view.
bool RayTracing_IsOn(const RendererFrameBuffer* buffer, uint32_t effects = UINT32_MAX);

// Whether rays have to know of something: it's near or large enough around the eye, and the lists have room for it.
bool RayTracing_Reaches(const RendererDrawItems* items, int32_t viewport, const Vec4& eye, const Vec4& centre,
                        float radius);
// Marks the viewport's items that rays are to know, once all of them are there.
void RayTracing_MarkItems(RendererDrawItems* items, const RendererFrameBuffer* buffer, int32_t viewport);
