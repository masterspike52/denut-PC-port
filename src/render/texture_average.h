#pragma once

struct D3DTexture;

namespace render
{
struct TextureAverage
{
    float value[4] = {0.5f, 0.5f, 0.5f, 0.5f}; // what a shader would read, red first
};

// That of all of a loader's texture, which is known from the first time on. Others count as being in the middle.
TextureAverage TextureAverage_Of(const D3DTexture& texture);
} // namespace render
