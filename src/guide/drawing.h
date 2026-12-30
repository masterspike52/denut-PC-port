#pragma once

#include <cstdint>
#include <optional>

#include "render/overlay.h"
#include "render/passes.h"

struct ImDrawData;
struct ImTextureData;

// Dear ImGui's draws with the game's renderer. All of it is for the renderer's thread.
namespace guide
{
class Drawing
{
public:
    explicit Drawing(render::Backend& backend) : m_backend(backend), m_images(backend, kImageCount) {}

    // Textures of 4 bytes a pixel, red first; their numbers are what ImGui's draws have.
    uint64_t MakeTexture(uint32_t width, uint32_t height, const uint8_t* pixels);
    void DropTexture(uint64_t texture);

    // Stands for the game's picture under what's drawn next, blurred by so many of the window's pixels.
    uint64_t BlurredPicture(float sigma);

    void Draw(const ImDrawData& data, const render::OverlayTarget& target);

private:
    static constexpr uint32_t kImageCount = 3;

    void Update(ImTextureData& texture);
    render::TextureId Blur(const render::OverlayTarget& target);

    render::Backend& m_backend;
    render::PassImages m_images;
    std::optional<float> m_blur;
};
} // namespace guide
