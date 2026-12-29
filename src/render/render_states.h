#pragma once

#include <cstdint>

#include "render/backend.h"
#include "render/draw_state.h"

// The Xbox's render state words and fetch constants in terms of the backend's.
namespace render
{
constexpr uint32_t kDepthWrites = 1u << kMaxTargets; // of Surfaces::Bind's writes, after a bit for each colour

// The colours and the depth that a draw can change, by its states and the colours its pixel shader has.
uint32_t WritesOf(const RenderStates& states, uint32_t shaderTargets);

constexpr uint32_t kAlphaAlways = 7; // the D3DCMPFUNC without a test

// The D3DCMPFUNC of the alpha test, kAlphaAlways without one.
uint32_t AlphaFuncOf(const RenderStates& states);
bool IsCoveredByAlpha(const RenderStates& states); // the alpha says how many of a pixel's samples are drawn

bool IsBlended(const RenderStates& states);
uint8_t CullOf(const RenderStates& states); // as PipelineState::cull
// RaySurface::alphaReference for draws that are blended, or 0 when it's in a way that rays don't know.
float SeeThroughOf(const RenderStates& states);

// Blending, depth, stencil and rasterizer states. culls is false for primitives that have no faces.
void ApplyStates(const RenderStates& states, uint32_t writes, bool culls, PipelineState* pipeline);
void ApplyValues(const RenderStates& states, DrawCall* draw); // the blend factor and the stencil reference

float DepthBiasOf(const RenderStates& states); // the constant part, in depth

struct LevelRange
{
    uint32_t first;
    uint32_t last;
};
// The levels a fetch constant wants, of those an image has.
LevelRange LevelsOf(const FetchConstant& fetch, uint32_t firstLevel, uint32_t levels);

// How the layers of a stack of pictures are read, as bits for the shaders.
uint32_t StackBits(const FetchConstant& fetch, const SamplerUse& use);

// levels is how many the sampler sees from the binding's first on, or 0 for all, so that few samplers differ.
SamplerState SamplerOf(const FetchConstant& fetch, const SamplerUse& use, bool volume, uint32_t levels);
} // namespace render
