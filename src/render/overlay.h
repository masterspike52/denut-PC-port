#pragma once

#include <cstdint>

#include "render/backend.h"
#include "render/shader_library.h"

// What's drawn over the game's pictures, on the renderer's thread as each is shown.
namespace render
{
struct OverlayTarget
{
    Backend& backend;
    ShaderObjects& shaders;
    TextureId window; // None while it shows nothing, as when it's minimised
    uint32_t width;
    uint32_t height;
    TextureId picture; // the game's, or None
    TextureId ramp;    // of the picture's colours, as surfaces.hlsl uses it
    Rect shown;        // the picture's place in the window
};
using Overlay = void (*)(const OverlayTarget& target);

void SetOverlay(Overlay overlay);
void DrawOverlay(const OverlayTarget& target);
} // namespace render
